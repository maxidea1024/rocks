#include "NetSendLineTestSupport.h"
#include "NetServerFilterTestSupport.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <string.h>

// 게임이 정하는 우선순위다(Docs/Design/GameNetworking 7.27절).
namespace rocks::net::test {
namespace net_server_prioritizer_tests_file {

using namespace reflection_fixture;
using namespace server_filter;

// filterData가 favored면 엔진의 답에 factor를 곱한다. 나머지는 그대로다.
class TestPrioritizer final : public NetPrioritizer {
public:
    double Weigh(const NetFilterConnection& connection,
                 const NetPriorityObject& object) const noexcept override {
        ++asked;
        lastConnection = connection;
        last = object;
        lastOf[object.object.filterData % 8] = object;
        return object.object.filterData == favored ? object.engineWeight * factor
                                                   : object.engineWeight;
    }

    uint32 favored = 1;
    double factor = 1.0;
    mutable uint32 asked = 0;
    mutable NetPriorityObject last{};
    mutable NetPriorityObject lastOf[8] = {};
    mutable NetFilterConnection lastConnection{}; // views는 보지 않는다
};

// 좁은 회선에서 몇 패킷이나 기다리는지다. 바뀌는 객체 40개 가운데 하나를 우대한다.
uint32 WaitOfFavored(ReplicationTypes& types, const NetPrioritizer* prioritizer,
                     float priority = 1.0f) noexcept {
    SendLine line(types, {.gap = 1});
    for (uint32 count = 0; count < 40; ++count) {
        const usize at =
            line.Add({.bytes = 200, .schedule = {.priority = count == 0 ? priority : 1.0f}});
        CHECK(line.Server().SetObjectFilterData(line.At(at).id, count == 0 ? 1 : 2));
    }

    line.Settle();
    line.Server().SetPrioritizer(prioritizer);
    for (uint32 pass = 0; pass < 200; ++pass) {
        for (usize at = 0; at < line.Count(); ++at) {
            line.Touch(at);
        }

        line.Step();
    }

    uint32 worst = 0;
    for (usize at = 1; at < line.Count(); ++at) {
        worst = line.WaitedPackets(at) > worst ? line.WaitedPackets(at) : worst;
    }

    CHECK(worst < 40); // 낮은 것도 간다
    return line.WaitedPackets(0);
}

// 엔진의 답에 곱하면 그만큼의 priority를 정한 것과 같다. 끝까지 자른다.
TEST(NetServerPrioritizer_AnswersReplaceTheWeight) {
    ReplicationTypes types;
    TestPrioritizer prioritizer;
    const uint32 plain = WaitOfFavored(types, nullptr);
    CHECK(WaitOfFavored(types, &prioritizer) == plain);
    prioritizer.factor = 4.0;
    const uint32 favored = WaitOfFavored(types, &prioritizer);
    CHECK((favored == WaitOfFavored(types, nullptr, 4.0f) && favored * 2 < plain));
    prioritizer.factor = 1.0e30;
    const uint32 most = WaitOfFavored(types, &prioritizer);
    CHECK((most == WaitOfFavored(types, nullptr, 100.0f) && most <= 2));
    prioritizer.factor = -5.0;
    CHECK(WaitOfFavored(types, &prioritizer) == WaitOfFavored(types, nullptr, 0.0001f));
}

// 셀 수 없는 답이면 엔진의 것을 쓰고 한 번 알린다. 다른 것으로 바꾸면 다시 한 번이다.
TEST(NetServerPrioritizer_BrokenAnswersAreReported) {
    ReplicationTypes types;
    TestPrioritizer broken;
    const uint32 plain = WaitOfFavored(types, nullptr);
    for (const double factor :
         {platform::PlatformMath::QuietNaN<double>(), platform::PlatformMath::Infinity<double>(),
          -platform::PlatformMath::Infinity<double>()}) {
        broken.factor = factor;
        LogCounter logs(types.allocator);
        CHECK((WaitOfFavored(types, &broken) == plain && logs.errors == 1));
    }

    LogCounter logs(types.allocator);
    FilterBed scene(types, 1);
    TestPrioritizer other;
    other.factor = platform::PlatformMath::QuietNaN<double>();
    const auto object = scene.bed.Add();
    CHECK(scene.Server().SetObjectFilterData(object.id, 1));
    const auto touch = [&](const NetPrioritizer* prioritizer) noexcept {
        scene.Server().SetPrioritizer(prioritizer);
        ++scene.bed.Server(object).score;
        scene.bed.server.Mark(object.root.Handle(), "score");
        scene.Sync();
    };
    touch(&broken);
    touch(&broken);
    CHECK(logs.errors == 1);
    touch(&other);
    CHECK(logs.errors == 2);
    touch(nullptr);
    touch(&other);
    CHECK(logs.errors == 3);
    scene.Server().SetPrioritizer(nullptr);
}

// 필요한 것이 모두 간다. 필수 객체와 파괴에는 묻지 않는다.
TEST(NetServerPrioritizer_ObjectsAreDescribed) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    TestPrioritizer prioritizer;
    TestFilter shown(Rule::Shown);
    scene.Show(shown, 0, ~uint64{0});
    scene.Add("Shown", shown);
    scene.SetTeam(0, 9);
    scene.Server().SetPrioritizer(&prioritizer);
    const auto root = scene.Spawn(500.0);
    const auto member = scene.Spawn(0.0);
    scene.Place(member.id, 77.0, root.id);
    const auto owned = scene.SpawnCustom("Shown", 3, 40.0, 0);
    const auto borrower = scene.SpawnCustom("Shown", 3, 99.0);
    CHECK(scene.Server().FollowJudgement(borrower.id, owned.id));
    const auto plain = scene.bed.Add({.sync = false});
    CHECK((scene.Server().SetObjectFilterData(member.id, 1) &&
           scene.Server().SetObjectFilterData(plain.id, 4)));
    scene.bed.Server(plain).SendTell(1);
    CHECK(scene.Server().SetSchedule(plain.id, {.priority = 3.0f}));
    scene.Sync();
    CHECK(prioritizer.asked == 5);
    const NetPriorityObject& first = prioritizer.lastOf[1];
    CHECK((first.object.actor == member.root.Handle() && first.object.hasPlace &&
           first.object.place.x == 500.0 && first.isNew && !first.isOwned &&
           !first.hasReliableRpc && first.distance > 0.45f && first.distance < 0.55f));
    const NetPriorityObject& second = prioritizer.lastOf[3];
    CHECK((second.object.hasPlace && second.object.place.x == 40.0 && second.distance == 0.0f));
    const NetPriorityObject& third = prioritizer.lastOf[4];
    CHECK((!third.object.hasPlace && third.priority == 3.0f && third.hasReliableRpc &&
           third.engineWeight == 12.0));
    CHECK((prioritizer.lastConnection.connectionId == scene.bed.Connection() &&
           prioritizer.lastConnection.filterData == 9));

    // Custom이었던 자리는 남지 않는다.
    scene.SetFilter(owned.id, NetObjectFilter::Always);
    CHECK(scene.Server().SetObjectFilterData(owned.id, 5));
    ++scene.bed.Server(owned).score;
    scene.bed.server.Mark(owned.root.Handle(), "score");
    scene.Sync(2);
    CHECK((prioritizer.lastOf[5].isOwned && !prioritizer.lastOf[5].isNew &&
           !prioritizer.lastOf[5].object.hasPlace));

    prioritizer.asked = 0;
    const NetObjectId targets[] = {plain.id};
    scene.Server().SetViewTargets(scene.bed.Connection(), targets);
    ++scene.bed.Server(plain).score;
    scene.bed.server.Mark(plain.root.Handle(), "score");
    scene.Server().Unregister(root.id);
    scene.Sync();
    CHECK((prioritizer.asked == 0 && scene.bed.Client().host.destroyed == 1));
    scene.Server().SetPrioritizer(nullptr);
    scene.Remove("Shown");
    scene.Sync();
}

} // namespace net_server_prioritizer_tests_file
} // namespace rocks::net::test
