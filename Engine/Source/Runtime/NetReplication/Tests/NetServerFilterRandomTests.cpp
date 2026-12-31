#include "NetServerFilterTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <NetBase/Tests/NetJobWorkers.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 게임이 정하는 필터를 단순한 계산과 견준다(Docs/Design/GameNetworking 7.26절).
namespace rocks::net::test {
namespace net_server_filter_random_tests_file {

using namespace reflection_fixture;
using namespace server_interest;
using namespace server_filter;

constexpr uint32 Clients = 3;
constexpr uint32 Values = 4;

// (연결, 객체)마다 마지막에 언제 무엇이라고 답했는지 적는다.
class RecordingFilter final : public NetFilter {
public:
    static constexpr uint32 MaxObjects = 64;

    bool Allows(const NetFilterConnection& connection,
                const NetFilterObject& object) const noexcept override {
        const bool allows = Answer(connection.connectionId, connection.filterData,
                                   object.filterData, object.hasPlace ? object.place.x : -1.0);
        Asked& entry = asked[connection.connectionId][object.actor.slot % MaxObjects];
        entry.pass = pass;
        entry.allows = allows;
        entry.actor = object.actor;
        return allows;
    }

    // 값, 자리, 표를 섞은 답이다. 자리가 없으면 x는 -1이다.
    bool Answer(uint32 connection, uint32 mine, uint32 theirs, double x) const noexcept {
        return ((table[connection % Clients][theirs] + mine) % 3 == 0) == (x < 50.0);
    }

    uint32 SlicePasses() const noexcept override {
        return slices;
    }

    bool UsesLeaveDelay() const noexcept override {
        return delays;
    }

    struct Asked {
        ObjectHandle actor{};
        uint32 pass = 0;
        bool allows = false;
    };

    uint32 slices = 1;
    bool delays = false;
    uint32 pass = 1; // 0은 물은 적이 없는 것이다
    uint32 table[Clients][Values] = {};
    mutable Asked asked[Clients + 1][MaxObjects] = {};
};

class RandomFilters {
public:
    static constexpr uint32 Count = 14;
    static constexpr uint32 FilterCount = 3; // 마지막 이름에는 필터가 없을 때가 많다
    static constexpr uint32 DelayPasses = 2;

    RandomFilters(ReplicationTypes& types, uint32 seed, NetJobRunner* judges) noexcept
        : scene_(types, Clients), random_(seed) {
        scene_.bed.server.judges = judges;
        constexpr uint32 Slices[] = {1, 3, 64};
        constexpr StringView Names[] = {"One", "Two", "Three"};
        for (uint32 at = 0; at < FilterCount; ++at) {
            filters_[at].slices = Slices[Below(3)];
            filters_[at].delays = Below(2) == 0;
            names_[at] = scene_.Named(Names[at]);
            Toggle(at);
        }

        auto group = scene_.Server().AddGroup("Few");
        REQUIRE(group);
        group_ = group.Value();
        for (Item& item : items_) {
            Create(item);
        }
    }

    ~RandomFilters() {
        for (uint32 at = 0; at < FilterCount; ++at) {
            scene_.Server().RemoveFilter(names_[at]);
        }

        scene_.Sync();
    }

    bool Run() noexcept {
        for (uint32 step = 0; step < 400; ++step) {
            for (uint32 change = Below(4); change != 0; --change) {
                Change();
            }

            if (!Pass()) {
                printf("  step %u\n", step);
                return false;
            }
        }

        // 조각과 지연까지 지나면 모두 지금의 답이다.
        for (uint32 pass = 0; pass < NetMaxSlicePasses + 2 * DelayPasses + 2; ++pass) {
            if (!Pass()) {
                printf("  quiet pass %u\n", pass);
                return false;
            }
        }

        return HasConverged();
    }

private:
    struct Item {
        FilterBed::Object object;
        NetObjectFilter filter = NetObjectFilter::Custom;
        uint32 name = 0;
        uint32 value = 0;
        uint32 owner = 0;
        bool isGrouped = false;
        double x = 0.0; // -1이면 루트가 없다
        uint32 parent = Count;
        // 필터의 이름이 정해진 패스다. 그 앞의 답은 지금 필터의 것이 아니다.
        uint32 since = 0;
        bool isFresh = true; // 다음 패스에 모든 연결에 묻는다
        int32 called = 0;
        uint32 stayed[Clients] = {}; // "아니오"가 온 뒤로 남아 있던 패스의 수다
        bool wasOpen[Clients] = {};  // 마지막 패스에 필터의 문이 열려 있었다
    };

    uint32 Below(uint32 limit) noexcept {
        return random_.NextUInt32Below(limit);
    }

    NetServerReplication& Server() noexcept {
        return scene_.Server();
    }

    double SomePlace() noexcept {
        return Below(6) == 0 ? -1.0 : static_cast<double>(Below(100));
    }

    uint32 Someone() noexcept {
        return Below(5) == 0 ? scene_.bed.Connection(Below(Clients)) : 0;
    }

    void Toggle(uint32 at) noexcept {
        if (isAdded_[at]) {
            Server().RemoveFilter(names_[at]);
        } else {
            CHECK(Server().AddFilter(names_[at], filters_[at]));
        }

        isAdded_[at] = !isAdded_[at];
        for (Item& item : items_) {
            if (item.name == at) {
                item.since = pass_;
                item.isFresh = true;
            }
        }
    }

    void Create(Item& item) noexcept {
        item = Item{.object = {},
                    .filter = Below(5) == 0 ? NetObjectFilter::Always : NetObjectFilter::Custom,
                    .name = Below(FilterCount),
                    .value = Below(Values),
                    .owner = Someone(),
                    .x = SomePlace(),
                    .since = pass_};
        item.object =
            scene_.bed.Add({.owner = item.owner == 0 ? -1 : static_cast<int32>(item.owner) - 1,
                            .filter = item.filter,
                            .sync = false,
                            .custom = {.name = names_[item.name], .data = item.value}});
    }

    void Change() noexcept {
        Item& item = items_[Below(Count)];
        const NetObjectId id = item.object.id;
        switch (Below(13)) {
        case 0:
        case 1:
            item.x = SomePlace();
            break;
        case 2:
            item.parent = Below(Count);
            break;
        case 3:
            item.parent = Count;
            break;
        case 4:
            item.owner = Someone();
            CHECK(Server().SetOwner(id, item.owner));
            break;
        case 5:
            item.isGrouped = !item.isGrouped;
            CHECK(Server().SetObjectGroup(id, item.isGrouped ? group_ : NetGroupId{}));
            break;
        case 6: {
            const uint32 at = Below(Clients);
            isMember_[at] = !isMember_[at];
            CHECK(Server().SetGroupMember(group_, scene_.bed.Connection(at), isMember_[at]));
            break;
        }
        case 7: {
            const auto filter = Below(4) == 0 ? NetObjectFilter::Always : NetObjectFilter::Custom;
            const uint32 name = Below(FilterCount);
            if (filter != item.filter || name != item.name) {
                item.since = pass_;
                item.isFresh = true;
            }

            item.filter = filter;
            item.name = name;
            CHECK(Server().SetFilter(id, filter, false, names_[name]));
            break;
        }
        case 8:
            item.value = Below(3) == 0 ? Below(Values) : item.value;
            CHECK(Server().SetObjectFilterData(id, item.value));
            item.isFresh = true;
            break;
        case 9: {
            const uint32 at = Below(Clients);
            data_[at] = Below(3);
            Server().SetFilterData(scene_.bed.Connection(at), data_[at]);
            isFresh_[at] = true;
            break;
        }
        case 10:
            filters_[Below(FilterCount)].table[Below(Clients)][Below(Values)] = Below(3);
            break;
        case 11:
            if (Below(3) == 0) {
                Toggle(Below(FilterCount));
            }

            break;
        default:
            Server().Unregister(id);
            Create(item);
            break;
        }

        Item& caller = items_[Below(Count)];
        scene_.bed.Server(caller.object).SendTell(++caller.called);
    }

    const Item* ParentOf(const Item& item) const noexcept {
        const Item* parent = item.parent == Count ? nullptr : &items_[item.parent];
        return parent != &item ? parent : nullptr;
    }

    // 판정을 정하는 것이다. 고리를 만들지 않게 번호가 작은 쪽으로만 올라간다.
    const Item& JudgeOf(const Item& item) const noexcept {
        const Item* parent = ParentOf(item);
        return parent != nullptr && item.parent < static_cast<uint32>(&item - items_) &&
                       item.filter == NetObjectFilter::Custom &&
                       parent->filter == NetObjectFilter::Custom && parent->name == item.name &&
                       parent->value == item.value
                   ? JudgeOf(*parent)
                   : item;
    }

    // NetGame이 패스마다 하는 일이다. 번호가 작은 것이 위라서 차례로 하면 된다.
    void Follow() noexcept {
        for (uint32 at = 0; at < Count; ++at) {
            Item& item = items_[at];
            const Item* parent = item.parent < at ? ParentOf(item) : nullptr;
            const bool isChanged = Server().FollowJudgement(
                item.object.id, parent != nullptr ? parent->object.id : NetObjectId{});
            item.isFresh = item.isFresh || isChanged;
        }

        for (const Item& item : items_) {
            const Vec3d place{item.x, 0.0, 0.0};
            Server().NotePlace(item.object.id, item.x < 0.0 ? nullptr : &place, false);
        }
    }

    bool Pass() noexcept {
        Follow();
        for (RecordingFilter& filter : filters_) {
            filter.pass = pass_;
        }

        scene_.bed.Pass();
        const bool isRight = Matches();
        for (uint32 at = 0; at < Clients; ++at) {
            for (const Item& item : items_) {
                CHECK(Server().MatchesScope(scene_.bed.Connection(at), item.object.id));
            }

            (void)Deliver(scene_.bed.server, scene_.bed.Client(at), scene_.bed.Connection(at));
            isFresh_[at] = false;
        }

        for (Item& item : items_) {
            item.isFresh = false;
            for (uint32 at = 0; at < Clients; ++at) {
                item.wasOpen[at] = IsOpenFor(item, at);
                item.stayed[at] = DoorOf(item, at) == Door::Asks ? item.stayed[at] : 0;
            }
        }

        ++pass_;
        return isRight;
    }

    bool Answer(const Item& item, uint32 at) const noexcept {
        const Item& judge = JudgeOf(item);
        return isAdded_[item.name] && filters_[item.name].Answer(scene_.bed.Connection(at),
                                                                 data_[at], judge.value, judge.x);
    }

    // 문이 먼저다. 남은 것은 필터의 답이다.
    enum class Door : uint8 {
        Shut,
        Open,
        Asks
    };

    Door DoorOf(const Item& item, uint32 at) const noexcept {
        return item.isGrouped && !isMember_[at] ? Door::Shut
               : item.filter == NetObjectFilter::Always || item.owner == scene_.bed.Connection(at)
                   ? Door::Open
                   : Door::Asks;
    }

    bool Fail(const char* why, const Item& item, uint32 at) const noexcept {
        printf("  client %u, object %u: %s (filter %u, value %u, judged by %u)\n", at,
               item.object.id.Index(), why, item.name, item.value, JudgeOf(item).object.id.Index());
        return false;
    }

    bool Matches() noexcept {
        for (uint32 at = 0; at < Clients; ++at) {
            const uint32 connection = scene_.bed.Connection(at);
            for (Item& item : items_) {
                const bool has = scene_.Has(item.object.id, at);
                const Door door = DoorOf(item, at);
                if (door != Door::Asks) {
                    if (has != (door == Door::Open)) {
                        return Fail("a door was ignored", item, at);
                    }

                    continue;
                }

                const Item& judge = JudgeOf(item);
                if (!isAdded_[item.name]) {
                    if (has) {
                        return Fail("it is open without a filter", item, at);
                    }

                    continue;
                }

                const RecordingFilter& filter = filters_[item.name];
                const ObjectHandle actor = judge.object.root.Handle();
                const RecordingFilter::Asked& asked =
                    filter.asked[connection][actor.slot % RecordingFilter::MaxObjects];
                if (!(asked.actor == actor) || asked.pass == 0) {
                    return Fail("nobody asked", item, at);
                }

                // 이번에 물었어야 하는 것이다.
                const bool isDue = judge.isFresh || isFresh_[at] || filter.slices == 1;
                if (isDue && asked.pass != pass_) {
                    return Fail("the question waited", item, at);
                }

                if (pass_ - asked.pass >= filter.slices) {
                    return Fail("the question waited too long", item, at);
                }

                // 마지막 답이 "예"면 있고, "아니오"면 없거나 떠나는 중이다.
                if (asked.allows && !has) {
                    return Fail("a yes was ignored", item, at);
                }

                // "아니오"인데 남은 것은 앞의 패스에도 열려 있었고, 그 뒤로 필터가 그대로여야 한다.
                uint32& stayed = item.stayed[at];
                stayed = !asked.allows && has ? stayed + 1 : 0;
                if (stayed != 0 &&
                    (!filter.delays || item.since == pass_ || !item.wasOpen[at] ||
                     !scene_.Interest().IsLeaving(connection, item.object.id.Index()) ||
                     stayed > DelayPasses)) {
                    return Fail("a no was ignored", item, at);
                }

                // 이끄는 것이 소유나 그룹 때문에 다르게 보이면 견줄 수 없다.
                if (&judge != &item && DoorOf(judge, at) == Door::Asks &&
                    has != scene_.Has(judge.object.id, at)) {
                    return Fail("it left its judge", item, at);
                }
            }

            for (const Item& child : items_) {
                for (const Item& parent : items_) {
                    if (Server().IsSeenWith(child.object.id, parent.object.id) &&
                        scene_.Has(child.object.id, at) && !scene_.Has(parent.object.id, at)) {
                        return Fail("its parent is missing", child, at);
                    }
                }

                const RpcEvents* mine = scene_.bed.On(child.object, at);
                for (usize entry = 1; mine != nullptr && entry < mine->log.Size(); ++entry) {
                    if (mine->log[entry] <= mine->log[entry - 1]) {
                        return Fail("its calls ran out of order", child, at);
                    }
                }
            }
        }

        return true;
    }

    // 필터의 문이 열려 있는지다. 그룹이나 소유 때문에 레코드로 알 수 없으면 답으로 안다.
    bool IsOpenFor(const Item& item, uint32 at) noexcept {
        if (DoorOf(item, at) == Door::Asks) {
            return scene_.Has(item.object.id, at);
        }

        const ObjectHandle actor = JudgeOf(item).object.root.Handle();
        const uint32 connection = scene_.bed.Connection(at);
        const RecordingFilter::Asked& asked =
            filters_[item.name].asked[connection][actor.slot % RecordingFilter::MaxObjects];
        return item.filter == NetObjectFilter::Custom &&
               ((asked.actor == actor && asked.allows) ||
                scene_.Interest().IsLeaving(connection, item.object.id.Index()));
    }

    bool HasConverged() noexcept {
        bool isRight = scene_.bed.Rpcs().HeldCalls() == 0;
        for (uint32 at = 0; at < Clients; ++at) {
            for (const Item& item : items_) {
                const Door door = DoorOf(item, at);
                const bool expected =
                    door == Door::Open || (door == Door::Asks && Answer(item, at));
                if ((scene_.bed.On(item.object, at) != nullptr) != expected) {
                    isRight = Fail("it differs at the end", item, at);
                }
            }
        }

        return isRight;
    }

    // scene_이 끝날 때까지 산다.
    RecordingFilter filters_[FilterCount];
    FilterBed scene_;
    RandomStream random_;
    Name names_[FilterCount];
    bool isAdded_[FilterCount] = {};
    NetGroupId group_{};
    bool isMember_[Clients] = {};
    uint32 data_[Clients] = {};
    bool isFresh_[Clients] = {};
    Item items_[Count];
    uint32 pass_ = 1;
};

TEST(NetServerFilter_RandomChangesFollowTheAnswers) {
    ReplicationTypes types;
    NetJobWorkers workers(3);
    NetJobRunner judges;
    judges.SetWorkers(&workers.scheduler);
    for (uint32 seed = 1; seed <= 24; ++seed) {
        if (seed % 2 == 0) {
            judges.SetParallel();
        } else {
            judges.SetShuffled(seed, 3);
        }

        auto run = UniquePtr<RandomFilters>::TryMake(types.allocator, types, seed * 7'919,
                                                     seed % 3 == 0 ? nullptr : &judges);
        REQUIRE(run);
        if (!run.Value()->Run()) {
            printf("  seed %u\n", seed);
            CHECK(false);
        }
    }
}

} // namespace net_server_filter_random_tests_file
} // namespace rocks::net::test
