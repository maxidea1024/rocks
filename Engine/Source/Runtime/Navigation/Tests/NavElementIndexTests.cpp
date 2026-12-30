// nav element 색인 시험이다(Docs/Design/Navigation 4.10절 NV4a3a): 켜기 전 거부, 넣기·고치기·빼기,
// handle 순 질의(닿음 포함), 자리 재사용, 잘못된 상자·종류 거부, 끄기.
#include "../Private/NavElementIndex.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

namespace rocks::test::nav_element_index_tests_file {

namespace {

using navigation::NavElementIndex;
using navigation::NavElementKind;

// 시험 handle이다(registry 하나, slot 번호).
ObjectHandle Handle(uint32 slot) noexcept {
    return ObjectHandle{1u, slot, 1u};
}

Box<double> At(double x, double half = 50.0) noexcept {
    return Box<double>(Vec3d(x - half, -half, -half), Vec3d(x + half, half, half));
}

// 상자·종류만 있는 요소를 넣는다(localBounds 없음).
Result<void> SetBox(NavElementIndex& index, ObjectHandle handle, const Box<double>& bounds,
                    NavElementKind kind) noexcept {
    navigation::NavIndexedElement element;
    element.bounds = bounds;
    element.kind = kind;
    return index.Set(handle, element);
}

bool Same(const Array<ObjectHandle>& found, std::initializer_list<uint32> slots) noexcept {
    if (found.Size() != slots.size()) {
        return false;
    }

    usize i = 0;
    for (const uint32 slot : slots) {
        if (!(found[i++] == Handle(slot))) {
            return false;
        }
    }

    return true;
}

} // namespace

// 요소가 바뀔 때만 판이 오른다.
TEST(NavIndex_RevisionFollowsChanges) {
    NavElementIndex index;
    uint64 last = index.Revision();
    const auto advanced = [&]() noexcept {
        const bool changed = index.Revision() > last;
        last = index.Revision();
        return changed;
    };
    CHECK(!SetBox(index, Handle(1), At(0.0), NavElementKind::Geometry) && !advanced());
    REQUIRE(index.Activate());
    CHECK(advanced());
    REQUIRE(SetBox(index, Handle(1), At(0.0), NavElementKind::Geometry));
    CHECK(advanced());
    // 같은 값이라도 다시 넣으면 형상이 바뀌었을 수 있다.
    REQUIRE(SetBox(index, Handle(1), At(0.0), NavElementKind::Geometry));
    CHECK(advanced());
    CHECK(!SetBox(index, Handle(2), At(0.0), NavElementKind::None) && !advanced());
    CHECK(!index.Remove(Handle(2)) && !advanced());
    SystemAllocator allocator;
    Array<ObjectHandle> found(allocator);
    REQUIRE(index.Query(At(0.0), found));
    index.Maintain();
    CHECK(!advanced());
    CHECK(index.Remove(Handle(1)) && advanced());
    index.Deactivate();
    CHECK(advanced());
}

TEST(NavIndex_RejectsBeforeActivate) {
    NavElementIndex index;
    CHECK(!index.IsActive());
    Result<void> set = SetBox(index, Handle(1), At(0.0), NavElementKind::Geometry);
    CHECK(!set && set.Error() == ErrorCode::NotReady);
    SystemAllocator allocator;
    Array<ObjectHandle> found(allocator);
    Result<void> queried = index.Query(At(0.0), found);
    CHECK(!queried && queried.Error() == ErrorCode::NotReady);
    CHECK(!index.Remove(Handle(1)));
}

TEST(NavIndex_QueryInHandleOrder) {
    // 넣은 차례와 상관없이 handle 순이고, 상자 닿음도 겹침이다. 고친 상자·뺀 요소를 따른다.
    NavElementIndex index;
    REQUIRE(index.Activate());
    REQUIRE(SetBox(index, Handle(7), At(0.0), NavElementKind::Geometry));
    REQUIRE(SetBox(index, Handle(3), At(80.0), NavElementKind::Obstacle));
    REQUIRE(SetBox(index, Handle(5), At(5000.0), NavElementKind::ModifierVolume));
    CHECK(index.Count() == 3u);
    SystemAllocator allocator;
    Array<ObjectHandle> found(allocator);
    REQUIRE(index.Query(Box<double>(Vec3d(-10.0, -10.0, -10.0), Vec3d(30.0, 10.0, 10.0)), found));
    CHECK(Same(found, {3, 7}));

    // 닿음(상자 끝 = 질의 끝)도 겹침이다.
    found.Clear();
    REQUIRE(index.Query(Box<double>(Vec3d(130.0, 0.0, 0.0), Vec3d(200.0, 1.0, 1.0)), found));
    CHECK(Same(found, {3}));

    // 고치기: 7을 멀리 옮기고 종류를 바꾼다.
    REQUIRE(SetBox(index, Handle(7), At(5000.0), NavElementKind::Bounds));
    const navigation::NavIndexedElement* moved = index.Find(Handle(7));
    REQUIRE(moved != nullptr);
    CHECK(moved->kind == NavElementKind::Bounds);
    CHECK(moved->bounds.min.x == 4950.0);
    found.Clear();
    REQUIRE(index.Query(At(0.0), found));
    CHECK(Same(found, {3}));
    found.Clear();
    REQUIRE(index.Query(At(5000.0), found));
    CHECK(Same(found, {5, 7}));

    // 빼기와 out 뒤에 더하기(앞 내용은 그대로).
    CHECK(index.Remove(Handle(5)));
    CHECK(!index.Remove(Handle(5)));
    CHECK(index.Find(Handle(5)) == nullptr);
    REQUIRE(index.Query(At(5000.0), found));
    CHECK(Same(found, {5, 7, 7}));
    CHECK(index.Count() == 2u);
}

TEST(NavIndex_ReusesSlotsAndRejectsInvalid) {
    NavElementIndex index;
    REQUIRE(index.Activate());
    for (uint32 slot = 1; slot <= 4; ++slot) {
        REQUIRE(SetBox(index, Handle(slot), At(static_cast<double>(slot) * 1000.0),
                       NavElementKind::Geometry));
    }

    CHECK(index.Remove(Handle(2)));
    CHECK(index.Remove(Handle(3)));
    REQUIRE(SetBox(index, Handle(9), At(2000.0), NavElementKind::Geometry));
    REQUIRE(SetBox(index, Handle(8), At(3000.0), NavElementKind::Geometry));
    CHECK(index.Count() == 4u);
    SystemAllocator allocator;
    Array<ObjectHandle> found(allocator);
    REQUIRE(index.Query(Box<double>(Vec3d(0.0, -1.0, -1.0), Vec3d(5000.0, 1.0, 1.0)), found));
    CHECK(Same(found, {1, 4, 8, 9}));

    // 잘못된 상자·None은 거부하고 색인은 그대로다.
    const double nan = platform::PlatformMath::QuietNaN<double>();
    Result<void> bad =
        SetBox(index, Handle(1), Box<double>(Vec3d(nan, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0)),
               NavElementKind::Geometry);
    CHECK(!bad && bad.Error() == ErrorCode::InvalidArgument);
    Result<void> inverted =
        SetBox(index, Handle(1), Box<double>(Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 1.0)),
               NavElementKind::Geometry);
    CHECK(!inverted && inverted.Error() == ErrorCode::InvalidArgument);
    Result<void> none = SetBox(index, Handle(1), At(0.0), NavElementKind::None);
    CHECK(!none && none.Error() == ErrorCode::InvalidArgument);
    REQUIRE(index.Find(Handle(1)) != nullptr);
    CHECK(index.Find(Handle(1))->bounds.min.x == 950.0);
    Result<void> badQuery =
        index.Query(Box<double>(Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 1.0)), found);
    CHECK(!badQuery && badQuery.Error() == ErrorCode::InvalidArgument);

    // 끄면 비고, 다시 켜면 빈 색인이다.
    index.Deactivate();
    CHECK(!index.IsActive());
    CHECK(index.Count() == 0u);
    REQUIRE(index.Activate());
    found.Clear();
    REQUIRE(index.Query(Box<double>(Vec3d(0.0, -1.0, -1.0), Vec3d(5000.0, 1.0, 1.0)), found));
    CHECK(found.IsEmpty());
}

} // namespace rocks::test::nav_element_index_tests_file
