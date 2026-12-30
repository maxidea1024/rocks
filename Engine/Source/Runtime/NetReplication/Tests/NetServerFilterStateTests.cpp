#include "NetServerFilterTestSupport.h"

#include <Base/InitializerList.h>

// 필터가 있는 객체의 상태가 바뀌는 길이다(Docs/Design/GameNetworking 7.25–7.27절): 기다리는 것,
// 빌려 쓰는 것, 떠나는 중인 것이 필터나 판정하는 것을 바꾼다.
namespace rocks::net::test {
namespace net_server_filter_state_tests_file {

using namespace reflection_fixture;
using namespace server_interest;
using namespace server_filter;
using Object = FilterBed::Object;

constexpr uint64 Everything = ~uint64{0};

// 앞의 객체를 받던 연결이라고 그 번호를 이어 쓰는 객체까지 받지 않는다.
TEST(NetServerFilter_ReusedNumbersStartHidden) {
    ReplicationTypes types;
    FilterBed scene(types, 1, {.maxObjects = 2});
    TestFilter shown(Rule::Shown);
    scene.Add("Shown", shown);
    scene.Show(shown, 0, Everything);
    const Object first = scene.SpawnCustom("Shown");
    scene.Sync(2);
    CHECK((scene.Has(first.id) && scene.Spawned() == 1));
    scene.Server().Unregister(first.id);
    scene.Sync(4);

    const Object next = scene.Make("Shown");
    REQUIRE(next.id.Index() == first.id.Index());
    CHECK(!scene.Has(next.id));
    scene.Sync(3);
    CHECK((!scene.Has(next.id) && scene.Spawned() == 1));
    scene.Put(next.id, 0.0);
    scene.Sync();
    CHECK((scene.Has(next.id) && scene.Spawned() == 2));
    scene.Remove("Shown");
    scene.Sync();
}

// 자리를 기다리던 것이 필터를 그만두거나 필터가 없어지면 더 기다리지 않는다.
TEST(NetServerFilter_WaitingEndsWithTheFilter) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    TestFilter shown(Rule::Shown);
    scene.Add("Shown", shown);
    scene.Show(shown, 0, Everything);
    const Object opened = scene.Make("Shown");
    const Object closed = scene.Make("Shown");
    scene.Sync(2);
    CHECK(scene.Interest().IsHeld(opened.id.Index()));
    CHECK(scene.Interest().IsHeld(closed.id.Index()));
    scene.bed.Server(opened).SendTell(1);
    scene.bed.Server(closed).SendTell(1);
    scene.Sync(2);
    CHECK(scene.bed.Rpcs().HeldCalls() == 2);

    scene.SetFilter(opened.id, NetObjectFilter::Always);
    CHECK(!scene.Interest().IsHeld(opened.id.Index()));
    scene.Sync(2);
    CHECK((scene.bed.Heard(opened, 1, 1) && scene.bed.Rpcs().HeldCalls() == 1));

    scene.Remove("Shown");
    scene.Sync(2);
    CHECK((!scene.Interest().IsHeld(closed.id.Index()) && !scene.Has(closed.id)));
    CHECK(scene.bed.Rpcs().HeldCalls() == 0);

    // 자리는 아직 오지 않았다.
    scene.Add("Shown", shown);
    scene.Sync(2);
    CHECK((scene.Interest().IsHeld(closed.id.Index()) && !scene.Has(closed.id)));
    scene.Put(closed.id, 0.0);
    scene.Sync();
    CHECK(scene.Has(closed.id));
    scene.Remove("Shown");
    scene.Sync();
}

// 자리를 기다리는 동안에는 알리지 않고, 첫 답이 "아니오"면 알린다.
TEST(NetServerFilter_LateRefusalsAreReported) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    LogCounter logs(types.allocator);
    TestFilter shown(Rule::Shown);
    scene.Add("Shown", shown);
    const Object object = scene.Make("Shown");
    const NetObjectId targets[] = {object.id};
    scene.Server().SetViewTargets(scene.bed.Connection(), targets);
    scene.Sync(3);
    CHECK(logs.warnings == 0);
    scene.Put(object.id, 0.0);
    scene.Sync(3);
    CHECK((!scene.Has(object.id) && logs.warnings == 1));
    scene.Remove("Shown");
    scene.Sync();
}

// 판정하는 것이 스스로 정하지 않게 되거나 다른 필터를 쓰면 다시 구할 때까지 그대로 둔다.
TEST(NetServerFilter_ChangedJudgesAreNotFollowed) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    TestFilter shown(Rule::Shown);
    TestFilter other(Rule::Shown);
    scene.Add("Shown", shown);
    scene.Add("Other", other);
    scene.Show(shown, 0, 2);
    const Object scope = scene.SpawnCustom("Shown", 1);
    const Object weapon = scene.SpawnCustom("Shown", 1);
    const Object pawn = scene.SpawnCustom("Shown", 1);
    NetServerReplication& server = scene.Server();
    const auto isHeld = [&](const Object& object) noexcept {
        return scene.Interest().IsHeld(object.id.Index());
    };
    CHECK(server.FollowJudgement(scope.id, weapon.id));
    scene.Sync(2);
    CHECK((scene.Has(scope.id) && !isHeld(scope)));

    // 위의 것이 다른 것에 붙었다.
    CHECK(server.FollowJudgement(weapon.id, pawn.id));
    scene.Sync(2);
    CHECK((isHeld(scope) && !isHeld(weapon) && scene.Has(scope.id)));
    CHECK((server.FollowJudgement(scope.id, weapon.id) && server.JudgeOf(scope.id) == pawn.id));
    scene.Sync();
    CHECK((!isHeld(scope) && scene.Has(scope.id)));

    // 값은 같고 이름만 바뀐다.
    CHECK(server.SetFilter(pawn.id, NetObjectFilter::Custom, false, scene.Named("Other")));
    scene.Put(pawn.id, 0.0);
    scene.Sync(2);
    CHECK((!scene.Has(pawn.id) && scene.Has(weapon.id) && isHeld(weapon) && isHeld(scope)));

    // 판정하는 것이 아직 자리를 기다린다.
    const Object vehicle = scene.Make("Shown", 1);
    CHECK((server.FollowJudgement(weapon.id, vehicle.id) &&
           server.FollowJudgement(scope.id, weapon.id)));
    scene.Sync(2);
    CHECK((!scene.Has(vehicle.id) && scene.Has(weapon.id) && scene.Has(scope.id)));
    CHECK((isHeld(vehicle) && isHeld(weapon) && isHeld(scope)));
    scene.Put(vehicle.id, 0.0);
    scene.Sync();
    CHECK((scene.Has(vehicle.id) && !isHeld(vehicle) && !isHeld(weapon) && !isHeld(scope)));

    // 판정하던 것도 필터도 없어졌다.
    server.Unregister(vehicle.id);
    scene.Sync(2);
    CHECK((isHeld(weapon) && scene.Has(weapon.id)));
    scene.Remove("Shown");
    scene.Sync();
    CHECK((!isHeld(weapon) && !scene.Has(weapon.id) && !scene.Has(scope.id)));
    scene.Remove("Other");
    scene.Sync();
}

// 딸린 것은 스스로 복제하는 것이 아니므로 판정을 빌려주지 않는다. 값이 같아도 그렇다.
TEST(NetServerFilter_CompanionsDoNotJudgeOthers) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    TestFilter shown(Rule::Shown);
    scene.Add("Shown", shown);
    auto root = scene.bed.server.Make<RpcEvents>();
    auto part = scene.bed.server.Make<RpcEvents>();
    const NetBasePart parts[] = {{.object = part.Handle()}};
    NetObjectDesc desc{.root = root.Handle(), .subobjects = parts};
    desc.filter = NetObjectFilter::Custom;
    desc.custom = {.name = scene.Named("Shown"), .data = 1};
    desc.origin = {.prefab = Guid{1, 2}, .layout = 7, .root = 2, .companion = true};
    auto companion = scene.Server().Register(desc, scene.bed.server.context);
    REQUIRE((companion && scene.Server().IsCompanion(companion.Value())));
    const Object object = scene.SpawnCustom("Shown", 1);
    CHECK(!scene.Server().FollowJudgement(object.id, companion.Value()));
    CHECK(scene.Server().JudgeOf(object.id) == object.id);
    scene.Remove("Shown");
    scene.Sync();
}

// 떠나는 중이던 표시는 떠나거나, 필터가 바뀌거나, 판정하던 것이 없어지면 함께 없어진다. 남으면
// 의존하는 것을 끌어오지 않는다.
TEST(NetServerFilter_LeavingEndsWithItsCause) {
    enum class End : uint8 {
        Expired,
        Removed,
        Changed,
        JudgeGone,
    };
    ReplicationTypes types;
    for (const End end : {End::Expired, End::Removed, End::Changed, End::JudgeGone}) {
        FilterBed scene(types, 1);
        TestFilter shown(Rule::Shown, 1, true);
        scene.Add("Shown", shown);
        scene.Show(shown, 0, 2);
        const Object pawn = scene.SpawnCustom("Shown", 1);
        const Object weapon = scene.SpawnCustom("Shown", 1);
        CHECK(scene.Server().FollowJudgement(weapon.id, pawn.id));
        scene.Sync(2);
        const auto isLeaving = [&](const Object& object) noexcept {
            return scene.Interest().IsLeaving(scene.bed.Connection(), object.id.Index());
        };
        scene.Show(shown, 0, 0);
        scene.Sync();
        CHECK((isLeaving(pawn) && isLeaving(weapon)));
        CHECK((scene.Has(pawn.id) && scene.Has(weapon.id)));
        switch (end) {
        case End::Expired:
            scene.Sync(3);
            CHECK((!scene.Has(pawn.id) && !scene.Has(weapon.id)));
            break;
        case End::Removed:
            scene.Remove("Shown");
            scene.Sync();
            CHECK((!scene.Has(pawn.id) && !scene.Has(weapon.id)));
            break;
        case End::Changed:
            scene.SetFilter(pawn.id, NetObjectFilter::Always);
            scene.SetFilter(weapon.id, NetObjectFilter::Always);
            CHECK((scene.Has(pawn.id) && scene.Has(weapon.id)));
            break;
        case End::JudgeGone:
            scene.Server().Unregister(pawn.id);
            scene.Sync();
            CHECK(scene.Has(weapon.id));
            break;
        }

        CHECK(((end == End::JudgeGone || !isLeaving(pawn)) && !isLeaving(weapon)));
        if (end != End::Removed) {
            scene.Remove("Shown");
        }

        scene.Sync();
    }
}

// 이름을 바꾼 뒤 판정을 기다렸어도 새 필터의 첫 "아니오"에는 지연이 없다.
TEST(NetServerFilter_WaitingKeepsTheFirstAnswerStrict) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    TestFilter hidden(Rule::Shown, 1, true);
    scene.Add("Hidden", hidden);
    const Object object = scene.bed.Add({.sync = false});
    scene.Sync(2);
    const Object pawn = scene.Make("Hidden");
    scene.Hide(object.id, "Hidden");
    CHECK(scene.Server().FollowJudgement(object.id, pawn.id));
    scene.Sync(2);
    CHECK((scene.Has(object.id) && scene.Interest().IsHeld(object.id.Index())));
    CHECK(scene.Server().FollowJudgement(object.id, NetObjectId{}));
    scene.Put(object.id, 0.0);
    scene.bed.Pass();
    CHECK(!scene.Has(object.id));

    // 한 번 답한 뒤의 "아니오"에는 있다.
    scene.Show(hidden, 0, Everything);
    scene.Sync(4);
    scene.Show(hidden, 0, 0);
    scene.Sync();
    CHECK((scene.Has(object.id) &&
           scene.Interest().IsLeaving(scene.bed.Connection(), object.id.Index())));
    scene.Remove("Hidden");
    scene.Sync();
}

// 받는 연결을 다시 정하기 전에 바꾼다. 아직 보내지 않은 것은 감추고, 소유해서 받던 것은 답이 올
// 때까지 둔다.
TEST(NetServerFilter_ChangesBeforeThePassLeakNothing) {
    ReplicationTypes types;
    FilterBed scene(types);
    TestFilter all(Rule::Shown);
    scene.Add("All", all);
    scene.Show(all, 1, Everything);
    const Object owned = scene.Spawn(0.0);
    const Object away = scene.Spawn(0.0);
    scene.Sync(2);

    // 접속자는 판정받았지만 객체는 아니다.
    const Object fresh = scene.bed.Add({.sync = false});
    CHECK(scene.Has(fresh.id));
    CHECK(scene.Server().SetFilter(fresh.id, NetObjectFilter::Custom, false, scene.Named("All")));
    CHECK((!scene.Has(fresh.id, 0) && !scene.Has(fresh.id, 1)));
    const uint32 before = scene.Spawned();
    scene.Sync(3);
    CHECK((!scene.Has(fresh.id, 0) && !scene.Has(fresh.id, 1) && scene.Spawned() == before));

    // 거리로 받지 못하던 연결은 답이 오기 전에 받지 못한다.
    CHECK(scene.Server().SetFilter(away.id, NetObjectFilter::Custom, false, scene.Named("All")));
    CHECK((scene.Has(away.id, 0) && !scene.Has(away.id, 1)));

    CHECK(scene.Server().SetOwner(owned.id, scene.bed.Connection(1)));
    CHECK(scene.Has(owned.id, 1));
    CHECK(scene.Server().SetFilter(owned.id, NetObjectFilter::Custom, false, scene.Named("All")));
    CHECK(scene.Server().SetOwner(owned.id, 0));
    CHECK((scene.Has(owned.id, 0) && scene.Has(owned.id, 1)));
    scene.Put(owned.id, 0.0);
    scene.Sync(2);
    CHECK((!scene.Has(owned.id, 0) && scene.Has(owned.id, 1) && scene.Spawned(1) == 1));
    scene.Remove("All");
    scene.Sync();
}

// 전체를 판정하지 않는 패스에 열려도 의존한 것이 같은 패스에 간다. 답을 빌려 열려도 그렇다.
TEST(NetServerFilter_OpenedSourcesBringAtOnce) {
    ReplicationTypes types;
    for (const bool isBorrowed : {false, true}) {
        FilterBed scene(types, 1);
        scene.Interest().SetSettings({.refineMs = 1'000});
        TestFilter shown(Rule::Shown);
        scene.Add("Shown", shown);
        const Object pawn = scene.SpawnCustom("Shown", 1);
        const Object weapon = scene.SpawnCustom("Shown", 1);
        CHECK(scene.Server().FollowJudgement(weapon.id, pawn.id));
        const Object target = scene.Spawn(Away);
        const Object& source = isBorrowed ? weapon : pawn;
        CHECK(scene.Interest().TryAddDependency(source.id.Index(), target.id.Index()));
        scene.Sync(3);
        CHECK((!scene.Has(source.id) && !scene.Has(target.id)));
        scene.Show(shown, 0, 2);
        scene.bed.Pass();
        CHECK(scene.Interest().Counts().full == 0);
        CHECK((scene.Has(source.id) && scene.Has(target.id)));
        scene.Remove("Shown");
        scene.Sync();
    }
}

} // namespace net_server_filter_state_tests_file
} // namespace rocks::net::test
