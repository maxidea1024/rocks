#include "NetServerFilterTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <NetReplication/NetFilterSet.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <string.h>

// 게임이 정하는 필터다(Docs/Design/GameNetworking 7.25·7.26절). 무작위로 섞는 시험은
// NetServerFilterRandomTests.cpp에 있다.
namespace rocks::net::test {
namespace net_server_filter_tests_file {

using namespace reflection_fixture;
using namespace server_interest;
using namespace server_filter;
using rocks::test::NFailAllocator;
using Object = FilterBed::Object;

TEST(NetServerFilter_NamesAreChecked) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    const TestFilter good(Rule::Team);
    const TestFilter never(Rule::Team, 0);
    const TestFilter most(Rule::Team, NetMaxSlicePasses);
    const TestFilter more(Rule::Team, NetMaxSlicePasses + 1);
    NetServerReplication& server = scene.Server();
    const Name name = scene.Named("Team");
    CHECK(server.AddFilter(Name{}, good).Error() == ErrorCode::InvalidArgument);
    CHECK(server.AddFilter(name, never).Error() == ErrorCode::InvalidArgument);
    CHECK(server.AddFilter(name, more).Error() == ErrorCode::InvalidArgument);
    server.RemoveFilter(name);
    CHECK(server.AddFilter(name, most));
    CHECK(server.AddFilter(name, good).Error() == ErrorCode::AlreadyExists);
    CHECK(server.AddFilter(scene.Named("Other"), good));
    server.RemoveFilter(name);
    server.RemoveFilter(name);
    CHECK(server.AddFilter(name, good));
    CHECK(server.SetObjectFilterData(NetObjectId{}, 1).Error() == ErrorCode::InvalidArgument);
    server.SetFilterData(99, 1);
    CHECK(!server.FollowJudgement(NetObjectId{}, NetObjectId{}));
    CHECK(server.JudgeOf(NetObjectId{}).IsNull());
}

// 접속하고 첫 판정 앞에 정한 값부터 쓰인다. 바꾸면 그 패스에 들고 난다. 소유자는 답과 무관하다.
TEST(NetServerFilter_TeamsSeeTheirOwn) {
    ReplicationTypes types;
    FilterBed scene(types);
    TestFilter team(Rule::Team);
    scene.Add("Team", team);
    scene.SetTeam(0, 1);
    scene.SetTeam(1, 2);
    const Object red = scene.SpawnCustom("Team", 1);
    const Object blue = scene.SpawnCustom("Team", 2);
    const Object unset = scene.SpawnCustom("Team", 0);
    const Object owned = scene.SpawnCustom("Team", 0, 0.0, 1);
    CHECK(!scene.Has(red.id));
    scene.Sync();
    const auto seen = [&](const Object& object, bool first, bool second) noexcept {
        return scene.Has(object.id, 0) == first && scene.Has(object.id, 1) == second;
    };
    CHECK((seen(red, true, false) && seen(blue, false, true) && seen(unset, false, false)));
    CHECK(seen(owned, false, true));
    CHECK((team.lastConnection.connectionId == scene.bed.Connection(1) &&
           team.lastConnection.filterData == 2));

    scene.SetTeam(0, 2);
    scene.Sync();
    CHECK((seen(red, false, false) && seen(blue, true, true) && seen(unset, false, false)));
    scene.SetData(unset.id, 2);
    scene.SetData(blue.id, 0);
    scene.Sync();
    CHECK((seen(blue, false, false) && seen(unset, true, true)));

    // 소유를 잃으면 필터의 답만 남는다.
    CHECK(scene.Server().SetOwner(owned.id, 0));
    CHECK(seen(owned, false, false));
    CHECK(scene.Server().SetOwner(owned.id, scene.bed.Connection(0)));
    CHECK(seen(owned, true, false));

    // 그룹은 필터도 이기지 못한다. 그동안에도 답은 묻는다.
    auto group = scene.Server().AddGroup("Few");
    REQUIRE(group);
    CHECK(scene.Server().SetObjectGroup(unset.id, group.Value()));
    CHECK(seen(unset, false, false));
    scene.SetTeam(1, 5);
    scene.Sync();
    CHECK(scene.Server().SetGroupMember(group.Value(), scene.bed.Connection(0), true));
    CHECK(scene.Server().SetGroupMember(group.Value(), scene.bed.Connection(1), true));
    CHECK(seen(unset, true, false));
}

// 필터에는 객체의 자리와 연결의 시점이 간다. 루트가 없으면 자리가 없다.
TEST(NetServerFilter_PlacesReachTheFilter) {
    ReplicationTypes types;
    FilterBed scene(types);
    TestFilter near(Rule::Near);
    scene.Add("Near", near);
    const Object object = scene.SpawnCustom("Near", 7, 10.0);
    scene.Sync();
    CHECK((scene.Has(object.id, 0) && !scene.Has(object.id, 1)));
    CHECK((near.lastObject.hasPlace && near.lastObject.place.x == 10.0 &&
           near.lastObject.filterData == 7 && near.lastObject.actor == object.root.Handle()));
    scene.Put(object.id, Away);
    scene.Sync();
    CHECK((!scene.Has(object.id, 0) && scene.Has(object.id, 1)));

    // 유한하지 않은 자리는 버린다.
    const Vec3d broken{1.0, platform::PlatformMath::Infinity<double>(), 0.0};
    scene.Server().NotePlace(object.id, &broken, false);
    scene.Sync();
    CHECK((near.lastObject.place.x == Away && scene.Has(object.id, 1)));
    scene.Server().NotePlace(object.id, nullptr, false);
    scene.Sync();
    CHECK((!near.lastObject.hasPlace && !scene.Has(object.id, 1)));
}

// 감춘 것은 한 번도 가지 않는다. 물려받은 것에 지연을 주면 샌다.
TEST(NetServerFilter_HiddenObjectsNeverGo) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    TestFilter none(Rule::Shown, 64, true);
    scene.Add("Nobody", none);

    // 만든 프레임에 바꾼다. 하나는 없는 이름이다.
    const Object fresh = scene.bed.Add({.sync = false});
    const Object unknown = scene.bed.Add({.sync = false});
    CHECK((scene.Has(fresh.id) && scene.Has(unknown.id)));
    scene.Hide(fresh.id, "Nobody");
    scene.Hide(unknown.id, "Unknown");
    CHECK((!scene.Has(fresh.id) && !scene.Has(unknown.id)));
    scene.Sync(4);
    CHECK(scene.Spawned() == 0);

    // 이미 받던 것은 첫 답에 바로 나간다. 지연은 이 필터가 "예"라고 한 것에만 있다.
    const Object old = scene.bed.Add({.sync = false});
    scene.Sync(2);
    CHECK((scene.Has(old.id) && scene.Spawned() == 1));

    // 접속한 프레임에 바꾼다.
    ClientSide late(types);
    auto added = scene.Server().AddConnection(0);
    REQUIRE(added);
    const uint32 connection = added.Value();
    CHECK(scene.Server().RecordState(connection, old.id) == NetRecordState::Creating);
    scene.Hide(old.id, "Nobody");
    CHECK(scene.Has(old.id)); // 아직 묻지 않았다
    CHECK(scene.Server().RecordState(connection, old.id) == NetRecordState::None);
    scene.bed.Pass();
    CHECK(!scene.Has(old.id));
    for (uint32 pass = 0; pass < 6; ++pass) {
        scene.Sync();
        (void)Deliver(scene.bed.server, late, connection);
    }

    CHECK((late.host.spawned == 0 && scene.Spawned() == 1));
    scene.Server().RemoveConnection(connection);
}

// 자리를 읽기 전에는 묻지 않는다. 받던 연결은 그대로 두고 RPC는 쥔다.
TEST(NetServerFilter_QuestionsWaitForThePlace) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    TestFilter all(Rule::Shown);
    scene.Show(all, 0, ~uint64{0});
    scene.Add("All", all);
    const Object object = scene.Make("All");
    const Object old = scene.bed.Add({.sync = false});
    scene.Sync();
    CHECK((all.asked == 0 && !scene.Has(object.id)));
    CHECK(scene.Server().SetFilter(old.id, NetObjectFilter::Custom, false, scene.Named("All")));
    scene.bed.Server(object).SendTell(1);
    scene.bed.Server(old).SendTell(1);
    scene.Sync(3);
    CHECK((all.asked == 0 && !scene.Has(object.id) && scene.Has(old.id)));
    CHECK(scene.bed.Rpcs().HeldCalls() == 2);

    // 한쪽은 루트가 없고 다른 쪽은 자리가 있다.
    scene.Server().NotePlace(object.id, nullptr, false);
    scene.Put(old.id, 3.0);
    scene.Sync();
    CHECK((all.asked == 2 && scene.Has(object.id) && scene.Has(old.id)));
    CHECK((scene.bed.Heard(object, 1, 1) && scene.bed.Heard(old, 1, 1)));
    CHECK(scene.bed.Rpcs().HeldCalls() == 0);
}

// 없는 이름은 소유자에게만 가고 이름마다 한 번 알린다. 더하면 열리고, 빼면 지연 없이 닫힌다.
TEST(NetServerFilter_UnknownNamesReachTheOwner) {
    ReplicationTypes types;
    FilterBed scene(types);
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    const Object loose = scene.SpawnCustom("Late", 1);
    const Object owned = scene.SpawnCustom("Late", 1, 0.0, 1);
    const Object blank = scene.SpawnCustom("", 1);
    scene.Sync(2);
    CHECK((!scene.Has(loose.id, 0) && !scene.Has(loose.id, 1) && !scene.Has(owned.id, 0)));
    CHECK((scene.Has(owned.id, 1) && !scene.Has(blank.id)));
    CHECK((logs.errors == 2 && strstr(text.CStr(), "\"Late\"") != nullptr));

    auto first = UniquePtr<TestFilter>::TryMake(types.allocator, Rule::Shown, 64u, true);
    REQUIRE(first);
    scene.Show(*first.Value(), 0, ~uint64{0});
    scene.Add("Late", *first.Value());
    scene.Sync();
    CHECK((scene.Has(loose.id, 0) && !scene.Has(loose.id, 1) && scene.Has(owned.id, 0)));

    // 빼자마자 지운다. 같은 이름의 다른 필터에는 앞의 답이 남지 않는다.
    scene.Remove("Late");
    first.Value().Reset();
    scene.Sync();
    CHECK((!scene.Has(loose.id, 0) && !scene.Has(owned.id, 0) && scene.Has(owned.id, 1)));
    CHECK(logs.errors == 3);
    auto second = UniquePtr<TestFilter>::TryMake(types.allocator, Rule::Shown, 1u, true);
    REQUIRE(second);
    scene.Show(*second.Value(), 0, ~uint64{0});
    scene.Add("Late", *second.Value());
    scene.Sync();
    CHECK(scene.Has(loose.id, 0));
    TestFilter third(Rule::Shown, 64, true);
    scene.Remove("Late");
    scene.Add("Late", third);
    scene.bed.Pass();
    CHECK((!scene.Has(loose.id, 0) && third.asked == 4 && logs.errors == 3));
    scene.Remove("Late");
    scene.Sync();
}

// 64패스에 한 번 묻는 필터다. 기다리면 안 되는 것은 그 패스에 묻는다.
TEST(NetServerFilter_SomeQuestionsDoNotWait) {
    ReplicationTypes types;
    FilterBed scene(types);
    TestFilter slow(Rule::Shown, NetMaxSlicePasses);
    TestFilter other(Rule::Shown, NetMaxSlicePasses);
    scene.Add("Slow", slow);
    scene.Add("Other", other);
    const Object object = scene.SpawnCustom("Slow", 1);
    const auto flip = [&]() noexcept {
        for (TestFilter* filter : {&slow, &other}) {
            for (uint32 at = 0; at < 2; ++at) {
                scene.Show(*filter, at, ~filter->shown[scene.bed.Connection(at)]);
            }
        }
    };
    const auto isBoth = [&](bool expected) noexcept {
        return scene.Has(object.id, 0) == expected && scene.Has(object.id, 1) == expected;
    };
    scene.Sync();
    CHECK((slow.asked == 2 && isBoth(false)));
    slow.asked = 0;
    scene.Sync(NetMaxSlicePasses);
    CHECK(slow.asked == 2); // 연결마다 한 번이다

    // 셀이 바뀌어 처음부터 판정하는 것은 필터에 다시 물을 까닭이 아니다.
    slow.asked = 0;
    for (uint32 pass = 0; pass < NetMaxSlicePasses; ++pass) {
        scene.Server().Interest().ForceFull(scene.bed.Connection(0));
        scene.Server().Interest().ForceFull(scene.bed.Connection(1));
        scene.Sync();
    }

    CHECK(slow.asked == 2);

    // 같은 값을 다시 정한다. 자리를 옮긴다. 자리가 없어지고 생긴다. 이름을 바꾼다.
    bool expected = false;
    const auto follows = [&]() noexcept {
        expected = !expected;
        scene.Sync();
        return isBoth(expected);
    };
    flip();
    scene.SetData(object.id, 1);
    CHECK(follows());
    flip();
    scene.Put(object.id, 5.0, true);
    CHECK(follows());
    flip();
    scene.Server().NotePlace(object.id, nullptr, false);
    CHECK(follows());
    flip();
    scene.Put(object.id, 5.0);
    CHECK(follows());
    flip();
    CHECK(
        scene.Server().SetFilter(object.id, NetObjectFilter::Custom, false, scene.Named("Other")));
    CHECK(follows());
    flip();
    scene.Remove("Other");
    scene.Add("Other", other);
    CHECK(follows());

    // 연결의 값과 시점은 그 연결만 다시 묻는다.
    flip();
    scene.SetTeam(0, 0);
    scene.Sync();
    CHECK((scene.Has(object.id, 0) != expected && scene.Has(object.id, 1) == expected));
    scene.View(1, 0.0);
    CHECK(follows());

    // 새 연결의 첫 판정이다.
    auto added = scene.Server().AddConnection(0);
    REQUIRE(added);
    other.shown[added.Value()] = ~uint64{0};
    scene.bed.Pass();
    CHECK(scene.Server().RecordState(added.Value(), object.id) == NetRecordState::Creating);
    scene.Server().RemoveConnection(added.Value());
    scene.Remove("Slow");
    scene.Remove("Other");
    scene.Sync();
}

// 지연이 있으면 "아니오"가 이어진 뒤에 나간다. 조각과 무관하다. 그 전에 돌아오면 그대로다.
TEST(NetServerFilter_LeavingTakesAWhile) {
    ReplicationTypes types;
    for (const uint32 slices : {1u, 64u}) {
        FilterBed scene(types, 1);
        TestFilter shown(Rule::Shown, slices, true);
        TestFilter other(Rule::Shown, slices, true);
        scene.Add("Shown", shown);
        scene.Add("Other", other);
        scene.Show(shown, 0, ~uint64{0});
        const Object object = scene.SpawnCustom("Shown");
        scene.Sync(2);
        CHECK(scene.Has(object.id));
        const uint8 stream = scene.Stream(object.id);
        const uint32 index = object.id.Index();
        const uint32 connection = scene.bed.Connection();

        scene.Show(shown, 0, 0);
        scene.SetData(object.id, 0);
        scene.Sync(2);
        CHECK((scene.Has(object.id) && scene.Interest().IsLeaving(connection, index)));
        scene.Show(shown, 0, ~uint64{0});
        scene.Sync(); // 지연이 지나 다시 묻는다
        CHECK((scene.Has(object.id) && !scene.Interest().IsLeaving(connection, index)));
        CHECK((scene.Stream(object.id) == stream && scene.Spawned() == 1));

        scene.Show(shown, 0, 0);
        scene.SetData(object.id, 0);
        scene.Sync(2);
        CHECK(scene.Has(object.id));
        scene.Sync();
        CHECK(!scene.Has(object.id));

        // 떠나는 중에 이름을 바꾸면 새 필터의 첫 답이 정한다.
        scene.Show(shown, 0, ~uint64{0});
        scene.SetData(object.id, 0);
        scene.Sync(2);
        scene.Show(shown, 0, 0);
        scene.SetData(object.id, 0);
        scene.Sync();
        CHECK(scene.Interest().IsLeaving(connection, index));
        CHECK(scene.Server().SetFilter(object.id, NetObjectFilter::Custom, false,
                                       scene.Named("Other")));
        CHECK((scene.Has(object.id) && !scene.Interest().IsLeaving(connection, index)));
        scene.bed.Pass();
        CHECK(!scene.Has(object.id));

        // 지연이 0이면 바로다.
        scene.Interest().SetSettings({.leaveDelayMs = 0});
        scene.Show(other, 0, ~uint64{0});
        scene.SetData(object.id, 0);
        scene.Sync(2);
        CHECK(scene.Has(object.id));
        scene.Show(other, 0, 0);
        scene.SetData(object.id, 0);
        scene.bed.Pass();
        CHECK(!scene.Has(object.id));
        scene.Remove("Shown");
        scene.Remove("Other");
        scene.Sync();
    }
}

// 어느 필터에서 어느 필터로 바꿔도 계속 받을 연결은 끊기지 않고 쌓인 신뢰 RPC가 한 번씩 돈다.
TEST(NetServerFilter_ChangesKeepTheReceivers) {
    ReplicationTypes types;
    using enum NetObjectFilter;
    for (const NetObjectFilter from : {Always, OwnerOnly, Spatial, Custom}) {
        for (const NetObjectFilter to : {Always, OwnerOnly, Spatial, Custom}) {
            FilterBed scene(types);
            TestFilter all(Rule::Shown, 64, true);
            scene.Show(all, 0, ~uint64{0});
            scene.Add("All", all);
            // OwnerOnly가 끼면 소유한 연결이 이어 받는다. 아니면 소유자 없이 본다.
            const bool isOwned = from == OwnerOnly || to == OwnerOnly;
            const Object object = scene.bed.Add({.owner = isOwned ? 0 : -1, .sync = false});
            const auto change = [&](NetObjectFilter filter) noexcept {
                if (filter == Custom) {
                    scene.Hide(object.id, "All");
                } else {
                    scene.SetFilter(object.id, filter);
                    if (filter == Spatial) {
                        scene.Place(object.id, 0.0);
                    }
                }
            };
            change(from);
            scene.Sync(4);
            REQUIRE(scene.Has(object.id));
            CHECK(scene.Has(object.id, 1) == (from == Always));
            const uint8 stream = scene.Stream(object.id);
            const uint32 spawned = scene.Spawned();
            scene.bed.Server(object).SendTell(1);
            change(to);
            CHECK(scene.Has(object.id));
            // 멀거나 막혀 받지 못하던 연결은 새로 정하기 앞에도 받지 못한다.
            CHECK((to == Always || from == Always || !scene.Has(object.id, 1)));
            scene.bed.Server(object).SendTell(2);
            scene.Sync(4);
            CHECK((scene.bed.Heard(object, 1, 2) && scene.Stream(object.id) == stream));
            CHECK((scene.Spawned() == spawned && scene.Has(object.id, 1) == (to == Always)));
            scene.Remove("All");
        }
    }
}

// 한 프레임에 여러 번 바꾼다.
TEST(NetServerFilter_ChangesInOneFrameKeepTheReceivers) {
    ReplicationTypes types;
    FilterBed scene(types);
    TestFilter all(Rule::Shown, 64, true);
    scene.Show(all, 0, ~uint64{0});
    scene.Add("All", all);
    const Object object = scene.bed.Add();
    scene.Sync();
    const uint8 stream = scene.Stream(object.id);
    scene.bed.Server(object).SendTell(1);
    scene.Hide(object.id, "All");
    scene.SetFilter(object.id, NetObjectFilter::Spatial);
    scene.Place(object.id, 0.0);
    scene.bed.Server(object).SendTell(2);
    CHECK((scene.Has(object.id, 0) && scene.Has(object.id, 1)));
    scene.Sync();
    CHECK((scene.bed.Heard(object, 1, 2, 0) && scene.bed.Heard(object, 1, 2, 1)));
    CHECK(scene.bed.Rpcs().HeldCalls() == 0);
    scene.Sync(4);
    CHECK((scene.Has(object.id, 0) && !scene.Has(object.id, 1)));

    scene.Hide(object.id, "All");
    scene.SetFilter(object.id, NetObjectFilter::Always);
    scene.Hide(object.id, "All");
    scene.bed.Server(object).SendTell(3);
    scene.Sync(2);
    CHECK((scene.Has(object.id, 0) && !scene.Has(object.id, 1) && scene.Spawned(1) == 1));
    CHECK((scene.bed.Heard(object, 1, 3) && scene.Stream(object.id) == stream));

    // 아무것도 바뀌지 않는다. 다시 묻지도 않는다.
    all.asked = 0;
    CHECK(scene.Server().SetFilter(object.id, NetObjectFilter::Custom, false, scene.Named("All")));
    scene.Sync();
    CHECK(all.asked == 0);
    CHECK(scene.Interest().HasJudged(scene.bed.Connection()));
    scene.Remove("All");
    scene.Sync();
}

// 숨긴 뒤에 부른 것은 옛 연결에 가지 않고, 드러내며 부른 것은 새 연결에서 한 번 돈다.
TEST(NetServerFilter_CallsFollowTheAnswer) {
    ReplicationTypes types;
    FilterBed scene(types);
    TestFilter team(Rule::Team);
    scene.Add("Team", team);
    scene.SetTeam(0, 1);
    scene.SetTeam(1, 2);
    const Object open = scene.bed.Add({.sync = false});
    const Object object = scene.SpawnCustom("Team", 1);
    scene.Sync(2);
    CHECK((scene.bed.On(object, 0) != nullptr && scene.bed.On(object, 1) == nullptr));

    // 값을 바꾸고 부른다.
    scene.SetData(object.id, 2);
    scene.bed.Server(object).SendTell(1);
    CHECK((scene.bed.last.drop == NetRpcDrop::None && scene.bed.Rpcs().HeldCalls() == 1));
    scene.Sync(2);
    CHECK((scene.bed.On(object, 0) == nullptr && scene.bed.Heard(object, 1, 1, 1)));

    // 연결의 값을 바꾸고 부른다. 상관없는 연결의 것도 함께 쥔다.
    scene.SetTeam(0, 2);
    scene.bed.Server(object).SendTell(2);
    scene.bed.Server(open).SendTell(1);
    CHECK(scene.bed.Rpcs().HeldCalls() == 1);
    scene.Sync(2);
    CHECK((scene.bed.Heard(object, 2, 1, 0) && scene.bed.Heard(object, 1, 2, 1)));
    CHECK((scene.bed.Heard(open, 1, 1, 0) && scene.bed.Rpcs().HeldCalls() == 0));

    // Always이던 것을 숨기고 부른다.
    scene.Hide(open.id, "Team");
    scene.bed.Server(open).SendTell(2);
    scene.Sync(2);
    CHECK((scene.bed.On(open, 0) == nullptr && scene.bed.On(open, 1) == nullptr));
    CHECK(scene.bed.Client().host.destroyed == 2);
}

// 함께 판정하는 것은 모든 패스에서 같은 연결에 간다. 조각과 자리가 달라도 그렇다.
TEST(NetServerFilter_AttachedObjectsShareTheAnswer) {
    ReplicationTypes types;
    FilterBed scene(types);
    TestFilter near(Rule::Near, 3, true);
    scene.Add("Near", near);
    const Object pawn = scene.SpawnCustom("Near", 4);
    const Object weapon = scene.SpawnCustom("Near", 4, Away);
    const Object scope = scene.SpawnCustom("Near", 4, Away);
    const Object other = scene.SpawnCustom("Near", 5, Away);
    NetServerReplication& server = scene.Server();
    CHECK((server.FollowJudgement(weapon.id, pawn.id) && server.JudgeOf(weapon.id) == pawn.id));
    CHECK((server.FollowJudgement(scope.id, weapon.id) && server.JudgeOf(scope.id) == pawn.id));
    CHECK((!server.FollowJudgement(scope.id, weapon.id)));
    CHECK((!server.FollowJudgement(other.id, pawn.id) && server.JudgeOf(other.id) == other.id));
    const auto agrees = [&]() noexcept {
        for (uint32 at = 0; at < 2; ++at) {
            if (scene.Has(weapon.id, at) != scene.Has(pawn.id, at) ||
                scene.Has(scope.id, at) != scene.Has(pawn.id, at)) {
                return false;
            }
        }

        return true;
    };
    uint32 changes = 0;
    bool wasSeen = false;
    for (uint32 pass = 0; pass < 60; ++pass) {
        scene.Put(pawn.id, pass / 10 % 2 == 0 ? 0.0 : Away);
        scene.Sync();
        CHECK(agrees());
        changes += scene.Has(pawn.id) != wasSeen ? 1 : 0;
        wasSeen = scene.Has(pawn.id);
    }

    CHECK((changes == 6 && !scene.Has(other.id, 0) && scene.Has(other.id, 1)));

    // 떼면 자기 자리로 판정한다. 자리를 받을 때까지는 그대로다.
    scene.Put(pawn.id, 0.0);
    scene.Sync(8);
    CHECK((scene.Has(scope.id, 0) && !scene.Has(scope.id, 1)));
    CHECK(server.FollowJudgement(scope.id, NetObjectId{}));
    scene.Sync(8);
    CHECK((scene.Has(scope.id, 0) && !scene.Has(scope.id, 1)));
    scene.Put(scope.id, Away);
    scene.Sync(4);
    CHECK((!scene.Has(scope.id, 0) && scene.Has(scope.id, 1)));

    // 부모의 값이 바뀌면 빌릴 수 없다. 다시 구할 때까지 받던 연결을 두고 RPC를 쥔다.
    scene.SetData(pawn.id, 9);
    scene.SetData(weapon.id, 4);
    scene.bed.Server(weapon).SendTell(1);
    scene.Sync(2);
    CHECK((scene.Has(weapon.id, 0) && scene.bed.Rpcs().HeldCalls() == 1));
    CHECK((server.FollowJudgement(weapon.id, pawn.id) && server.JudgeOf(weapon.id) == weapon.id));
    scene.Put(weapon.id, 0.0);
    scene.Sync(2);
    CHECK((scene.Has(weapon.id, 0) && scene.bed.Heard(weapon, 1, 1)));
    scene.Remove("Near");
    scene.Sync();
}

// 같은 값을 다시 정하면, 빌려 쓰는 것에 정해도 판정하는 쪽에 묻고 두 쪽의 RPC를 쥔다.
TEST(NetServerFilter_RepeatedValuesAskTheJudge) {
    ReplicationTypes types;
    FilterBed scene(types);
    TestFilter shown(Rule::Shown, 64);
    scene.Add("Shown", shown);
    scene.Show(shown, 0, 2);
    const Object pawn = scene.SpawnCustom("Shown", 1);
    const Object weapon = scene.SpawnCustom("Shown", 1);
    CHECK(scene.Server().FollowJudgement(weapon.id, pawn.id));
    scene.Sync(2);
    CHECK((scene.Has(weapon.id, 0) && !scene.Has(weapon.id, 1)));
    for (const NetObjectId set : {pawn.id, weapon.id}) {
        const bool isSwapped = set == weapon.id;
        scene.Show(shown, 0, isSwapped ? 2 : 0);
        scene.Show(shown, 1, isSwapped ? 0 : 2);
        scene.SetData(set, 1);
        scene.bed.Server(weapon).SendTell(isSwapped ? 2 : 1);
        scene.bed.Server(pawn).SendTell(isSwapped ? 2 : 1);
        CHECK(scene.bed.Rpcs().HeldCalls() == 2);
        scene.Sync(2);
        const uint32 receiver = isSwapped ? 0 : 1;
        for (const Object* object : {&pawn, &weapon}) {
            CHECK((scene.bed.Heard(*object, isSwapped ? 2 : 1, 1, receiver) &&
                   scene.bed.On(*object, 1 - receiver) == nullptr));
        }
    }

    scene.Remove("Shown");
    scene.Sync();
}

// 판정하던 것이 없어지고 그 번호를 다른 객체가 쓴다. 필터가 달라도 남의 답을 빌리지 않는다.
TEST(NetServerFilter_EndedJudgesAreNotAsked) {
    ReplicationTypes types;
    FilterBed scene(types, 2, {.maxObjects = 4});
    TestFilter shown(Rule::Shown, 1, true);
    scene.Add("Shown", shown);
    scene.Show(shown, 0, 2);
    scene.Show(shown, 1, 0);
    Object pawn = scene.SpawnCustom("Shown", 1);
    const Object weapon = scene.SpawnCustom("Shown", 1);
    const Object filler = scene.bed.Add({.sync = false});
    CHECK(scene.Server().FollowJudgement(weapon.id, pawn.id));
    scene.Sync(2);
    const uint32 index = pawn.id.Index();
    scene.Server().Unregister(pawn.id);
    scene.Sync(4);
    CHECK((scene.Has(weapon.id, 0) && !scene.Has(weapon.id, 1)));
    CHECK(scene.Interest().IsHeld(weapon.id.Index()));
    pawn = scene.SpawnCustom("Shown", 1);
    REQUIRE(pawn.id.Index() == index);
    scene.Show(shown, 0, 0);
    scene.Show(shown, 1, 2);
    scene.Sync(4);
    CHECK((!scene.Has(pawn.id, 0) && scene.Has(pawn.id, 1)));
    CHECK((scene.Has(weapon.id, 0) && !scene.Has(weapon.id, 1)));
    CHECK(scene.Server().FollowJudgement(weapon.id, pawn.id));
    scene.Sync(4);
    CHECK((!scene.Has(weapon.id, 0) && scene.Has(weapon.id, 1) && scene.Has(filler.id)));
    scene.Remove("Shown");
    scene.Sync();
}

// 딸린 것이 이끄는 것의 설정을 통째로 따른다.
TEST(NetServerFilter_CopiedAudiencesShareTheAnswer) {
    ReplicationTypes types;
    FilterBed scene(types);
    TestFilter shown(Rule::Shown, 64);
    scene.Add("Shown", shown);
    scene.Show(shown, 0, 2);
    const Object leader = scene.SpawnCustom("Shown", 1);
    const Object member = scene.bed.Add({.sync = false});
    auto copied = scene.Server().CopyAudience(member.id, leader.id);
    CHECK((copied && copied.Value() && scene.Server().JudgeOf(member.id) == leader.id));
    copied = scene.Server().CopyAudience(member.id, leader.id);
    CHECK((copied && !copied.Value()));
    scene.Sync();
    CHECK((scene.Has(member.id, 0) && !scene.Has(member.id, 1) && shown.asked == 2));
    scene.SetData(leader.id, 2);
    copied = scene.Server().CopyAudience(member.id, leader.id);
    CHECK((copied && copied.Value()));
    scene.Sync();
    CHECK((!scene.Has(member.id, 0) && !scene.Has(leader.id, 0)));

    // Custom을 그만둔다.
    scene.SetFilter(leader.id, NetObjectFilter::Always);
    copied = scene.Server().CopyAudience(member.id, leader.id);
    CHECK((copied && copied.Value() && scene.Server().JudgeOf(member.id).IsNull()));
    CHECK((scene.Has(member.id, 0) && scene.Has(member.id, 1)));
    scene.Remove("Shown");
    scene.Sync();
}

TEST(NetServerFilter_SeenWithFollowsTheTable) {
    ReplicationTypes types;
    FilterBed scene(types);
    TestFilter team(Rule::Team);
    scene.Add("Team", team);
    const uint32 first = scene.bed.Connection(0);
    const uint32 second = scene.bed.Connection(1);
    const Object parent = scene.SpawnCustom("Team", 1);
    const Object child = scene.SpawnCustom("Team", 1);
    NetServerReplication& server = scene.Server();
    const auto seen = [&]() noexcept { return server.IsSeenWith(child.id, parent.id); };
    const auto own = [&](uint32 inner, uint32 outer) noexcept {
        CHECK((server.SetOwner(child.id, inner) && server.SetOwner(parent.id, outer)));
    };
    CHECK(!seen()); // 저마다 묻는다
    CHECK(server.FollowJudgement(child.id, parent.id));
    CHECK((seen() && server.IsSeenWith(parent.id, child.id)));
    own(first, 0);
    CHECK(!seen());
    own(first, second);
    CHECK(!seen());
    own(first, first);
    CHECK(seen());
    own(0, first);
    CHECK(seen());
    CHECK(server.SetObjectFilterData(parent.id, 2));
    CHECK(!seen());
    own(first, first);
    for (const NetObjectFilter filter : {NetObjectFilter::Always, NetObjectFilter::Spatial}) {
        scene.SetFilter(child.id, filter);
        CHECK(!seen());
    }

    scene.SetFilter(child.id, NetObjectFilter::OwnerOnly);
    CHECK(seen());
    own(0, 0);
    CHECK(!seen());
    own(first, second);
    CHECK(!seen());

    // Always 부모와는 언제나 함께 있다. 나머지와는 아니다.
    scene.SetFilter(parent.id, NetObjectFilter::Always);
    scene.Hide(child.id, "Team");
    CHECK(seen());
    scene.SetFilter(parent.id, NetObjectFilter::Spatial);
    CHECK(!seen());
    scene.Remove("Team");
    scene.Sync();
}

// 떠나는 중인 원본은 끌어오지 않는다. 다만 소유한 연결은 답과 무관하게 받는다.
TEST(NetServerFilter_LeavingSourcesBringNothing) {
    ReplicationTypes types;
    for (const uint32 slices : {1u, 64u}) {
        FilterBed scene(types);
        scene.View(1, Away / 2.0); // 두 연결 모두 대상에서 멀다
        TestFilter shown(Rule::Shown, slices, true);
        scene.Add("Shown", shown);
        scene.Show(shown, 0, 2);
        const Object source = scene.SpawnCustom("Shown", 1, 0.0, 1);
        const Object target = scene.Spawn(Away);
        CHECK(scene.Interest().TryAddDependency(source.id.Index(), target.id.Index()));
        scene.bed.Pass();
        CHECK((scene.Has(target.id, 0) && scene.Has(target.id, 1)));
        scene.Sync();

        // 원본의 지연이 끝나는 패스에 대상의 지연도 끝난다. 두 번 기다리지 않는다.
        scene.Show(shown, 0, 0);
        scene.SetData(source.id, 1);
        scene.Sync(2);
        CHECK((scene.Has(source.id, 0) && scene.Has(target.id, 0)));
        CHECK(scene.Interest().IsLeaving(scene.bed.Connection(0), target.id.Index()));
        scene.Sync();
        CHECK((!scene.Has(source.id, 0) && !scene.Has(target.id, 0)));
        CHECK((scene.Has(source.id, 1) && scene.Has(target.id, 1)));

        // 떠나던 것이 돌아오면 대상도 끊기지 않는다.
        scene.Show(shown, 0, 2);
        scene.SetData(source.id, 1);
        scene.Sync(2);
        CHECK(scene.Has(target.id, 0));
        const uint8 stream = scene.Stream(target.id);
        scene.Show(shown, 0, 0);
        scene.SetData(source.id, 1);
        scene.Sync(2);
        scene.Show(shown, 0, 2);
        scene.Sync(3);
        CHECK((scene.Has(target.id, 0) && scene.Stream(target.id) == stream));
        CHECK(!scene.Interest().IsLeaving(scene.bed.Connection(0), target.id.Index()));
        CHECK(scene.Spawned() == 4);

        // 소유한 연결에서 "예"였다가 "아니오"가 된다.
        scene.Show(shown, 1, 2);
        scene.SetData(source.id, 1);
        scene.Sync();
        scene.Show(shown, 1, 0);
        scene.SetData(source.id, 1);
        for (uint32 pass = 0; pass < 6; ++pass) {
            scene.Sync();
            CHECK((scene.Has(source.id, 1) && scene.Has(target.id, 1)));
            CHECK(!scene.Interest().IsLeaving(scene.bed.Connection(1), target.id.Index()));
        }

        scene.Remove("Shown");
        scene.Sync();
    }
}

// 떠나는 중에 필터를 바꾸면 떠나던 것이 남지 않는다. 남으면 모두에게 가는 원본이 아무것도 끌어오지
// 못하고, 다시 Custom이 됐을 때 지연 없이 사라진다.
TEST(NetServerFilter_ChangesForgetTheLeaving) {
    ReplicationTypes types;
    FilterBed scene(types);
    TestFilter shown(Rule::Shown, 1, true);
    scene.Add("Shown", shown);
    scene.Show(shown, 0, 2);
    const Object source = scene.SpawnCustom("Shown", 1);
    const Object target = scene.Spawn(Away / 2.0); // 두 연결 모두에서 멀다
    CHECK(scene.Interest().TryAddDependency(source.id.Index(), target.id.Index()));
    scene.Sync(2);
    const uint32 connection = scene.bed.Connection(0);
    CHECK((scene.Has(source.id) && scene.Has(target.id)));

    scene.Show(shown, 0, 0);
    scene.SetData(source.id, 1);
    scene.Sync();
    CHECK((scene.Has(source.id) && scene.Interest().IsLeaving(connection, source.id.Index())));
    scene.SetFilter(source.id, NetObjectFilter::Always);
    CHECK(!scene.Interest().IsLeaving(connection, source.id.Index()));
    scene.Sync(6);
    for (const uint32 at : {0u, 1u}) {
        CHECK((scene.Has(source.id, at) && scene.Has(target.id, at)));
        CHECK(scene.Server().LinkCounts(scene.bed.Connection(at)).leaving == 0);
    }

    scene.Remove("Shown");
    scene.Sync();
}

// 보고 있던 대상이 숨으면 한 번 알린다. 이번 패스에 열리는 것은 알리지 않는다.
TEST(NetServerFilter_HiddenTargetsAreReported) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    TestFilter shown(Rule::Shown, 1, true);
    scene.Add("Shown", shown);
    scene.Show(shown, 0, 2);
    const Object object = scene.Make("Shown", 1);
    const NetObjectId targets[] = {object.id};
    scene.Server().SetViewTargets(scene.bed.Connection(), targets);
    scene.Sync(2); // 자리를 기다린다
    CHECK(logs.warnings == 0);
    scene.Put(object.id, 0.0);
    scene.Sync(2);
    CHECK((scene.Has(object.id) && logs.warnings == 0));
    scene.Show(shown, 0, 0);
    scene.Sync(2);
    CHECK(logs.warnings == 0);
    scene.Sync(4);
    CHECK((!scene.Has(object.id) && logs.warnings == 1));
    CHECK(strstr(text.CStr(), "the filter \"Shown\" of the object keeps it away") != nullptr);
    scene.Remove("Shown");
    scene.Sync();
}

// 할당 실패마다 등록은 되거나 아무것도 바뀌지 않는다. 바꾸는 일은 실패하면 감춘 채로 있고, 다시
// 부르면 된다.
TEST(NetServerFilter_FailedAllocationsHide) {
    ReplicationTypes types;
    uint32 failures = 0;
    bool isDone = false;
    for (usize attempt = 1; !isDone; ++attempt) {
        NFailAllocator memory(types.allocator);
        ScopedNetAllocatorOverride scope(memory);
        FilterBed scene(types, 1);
        const Object object = scene.bed.Add();
        const Name name = scene.Named("Shown");
        TestFilter shown(Rule::Shown);
        scene.Show(shown, 0, ~uint64{0});
        memory.FailOnAttempt(attempt);
        const auto set = scene.Server().SetFilter(object.id, NetObjectFilter::Custom, false, name);
        isDone = memory.Attempts() < attempt;
        memory.DisableFailure();
        CHECK(static_cast<bool>(set) == isDone);
        if (!set) {
            ++failures;
            CHECK(set.Error() == ErrorCode::OutOfMemory);
            CHECK(scene.Server().FilterOf(object.id) == NetObjectFilter::Custom);
        }

        scene.Put(object.id, 0.0);
        scene.Sync();
        CHECK(!scene.Has(object.id));
        CHECK(scene.Server().AddFilter(name, shown));
        scene.Sync();
        CHECK(scene.Has(object.id) == isDone);
        CHECK(scene.Server().SetFilter(object.id, NetObjectFilter::Custom, false, name));
        scene.Sync();
        CHECK(scene.Has(object.id));
        scene.Server().RemoveFilter(name);
        scene.Sync();
        REQUIRE(attempt < 100);
    }

    CHECK(failures != 0);
}

// 이끄는 것이 필터의 이름을 적지 못했으면 딸린 것도 감춘다. 빈 이름의 필터를 찾았다고 알리지
// 않는다. 이끄는 것이 회복한 뒤에 다시 부르면 함께 간다.
TEST(NetServerFilter_LostNamesAreCopiedAsLost) {
    ReplicationTypes types;
    NFailAllocator memory(types.allocator);
    ScopedNetAllocatorOverride scope(memory);
    FilterBed scene(types, 1);
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    const Object leader = scene.bed.Add();
    const Object member = scene.bed.Add();
    const Name name = scene.Named("Shown");
    TestFilter shown(Rule::Shown);
    scene.Show(shown, 0, ~uint64{0});
    scene.Sync();
    REQUIRE((scene.Has(leader.id) && scene.Has(member.id)));
    memory.FailOnAttempt(1);
    const auto set = scene.Server().SetFilter(leader.id, NetObjectFilter::Custom, false, name);
    memory.DisableFailure();
    REQUIRE((!set && set.Error() == ErrorCode::OutOfMemory));
    REQUIRE(scene.Server().FilterOf(leader.id) == NetObjectFilter::Custom);

    auto copied = scene.Server().CopyAudience(member.id, leader.id);
    CHECK((!copied && copied.Error() == ErrorCode::OutOfMemory));
    CHECK(scene.Server().FilterOf(member.id) == NetObjectFilter::Custom);
    copied = scene.Server().CopyAudience(member.id, leader.id);
    CHECK((copied && !copied.Value())); // 이미 같다
    for (const NetObjectId id : {leader.id, member.id}) {
        scene.Put(id, 0.0);
    }

    scene.Sync(2);
    CHECK((!scene.Has(leader.id) && !scene.Has(member.id) && logs.errors == 0));

    REQUIRE(scene.Server().AddFilter(name, shown));
    REQUIRE(scene.Server().SetFilter(leader.id, NetObjectFilter::Custom, false, name));
    copied = scene.Server().CopyAudience(member.id, leader.id);
    CHECK((copied && copied.Value()));
    scene.Sync(2);
    CHECK((scene.Has(leader.id) && scene.Has(member.id) && logs.errors == 0));
    scene.Server().RemoveFilter(name);
    scene.Sync();
}

TEST(NetServerFilter_FailedRegistrationsChangeNothing) {
    ReplicationTypes types;
    uint32 failures = 0;
    bool isDone = false;
    for (usize attempt = 1; !isDone; ++attempt) {
        NFailAllocator memory(types.allocator);
        ScopedNetAllocatorOverride scope(memory);
        FilterBed scene(types, 1);
        const Name name = scene.Named("Shown");
        TestFilter shown(Rule::Shown);
        scene.Show(shown, 0, ~uint64{0});
        auto root = scene.bed.server.Make<RpcEvents>();
        const auto add = [&]() noexcept {
            return scene.Server().Register({.root = root.Handle(),
                                            .filter = NetObjectFilter::Custom,
                                            .custom = {.name = name}},
                                           scene.bed.server.context);
        };
        memory.FailOnAttempt(attempt);
        auto id = add();
        isDone = memory.Attempts() < attempt;
        const auto added = scene.Server().AddFilter(name, shown);
        memory.DisableFailure();
        CHECK((static_cast<bool>(id) || (!isDone && scene.Server().ObjectCount() == 0)));
        failures += id ? 0 : 1;
        if (!added) {
            CHECK(scene.Server().AddFilter(name, shown));
        }

        if (!id) {
            id = add();
            REQUIRE(id);
        }

        scene.Put(id.Value(), 0.0);
        scene.Sync();
        CHECK(scene.Has(id.Value()));
        scene.Server().RemoveFilter(name);
        scene.Sync();
        REQUIRE(attempt < 300);
    }

    CHECK(failures > 5);
}

// 진단은 왜 가지 않는지 말한다.
TEST(NetServerFilter_TextTellsWhy) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    TestFilter team(Rule::Team);
    const Object object = scene.Make("Team", 3);
    const Object weapon = scene.Make("Team", 3);
    CHECK(scene.Server().FollowJudgement(weapon.id, object.id));
    const auto says = [&](const Object& about, const char* expected) noexcept {
        StringBuilder<> text(types.allocator);
        CHECK(scene.Server().DescribeObject(about.id, {}, scene.bed.server.context, text));
        String copy(types.allocator);
        CHECK(copy.TryAppend(text.View()));
        return strstr(copy.CStr(), expected) != nullptr;
    };
    CHECK(says(object, "filter Custom"));
    CHECK(says(object, "  filter name \"Team\", filter data 3\n"));
    CHECK(says(weapon, "filter data 3, judged as "));
    CHECK(says(object, "(no filter is registered as \"Team\")"));
    scene.Add("Team", team);
    scene.bed.Pass();
    CHECK(says(object, "(its filter waits for its place)"));
    CHECK(says(weapon, "(its filter waits for its place)"));
    scene.Put(object.id, 0.0);
    scene.bed.Pass();
    CHECK(says(object, "(refused by filter \"Team\")"));
    scene.SetTeam(0, 2);
    CHECK(says(object, "(its filter has not been asked yet)"));
    scene.Remove("Team");
    scene.Sync();
}

} // namespace net_server_filter_tests_file
} // namespace rocks::net::test
