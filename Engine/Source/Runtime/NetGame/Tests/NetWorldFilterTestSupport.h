#pragma once

#include "NetInterestTestSupport.h"

#include <NetReplication/NetFilter.h>
#include <Platform/Sync.h>

// 게임이 정하는 필터를 World의 Actor에 쓰는 시험의 도구다(Docs/Design/GameNetworking 7.25–7.27절).
namespace rocks::net::test {

// 물은 것을 세고 마지막 자리를 적어 두는 필터다. 값은 0–63이다.
class GameRule final : public NetFilter {
public:
    enum class Rule : uint8 {
        Team, // 두 값이 같다. 0은 정하지 않은 것이다
        Open, // isOpen이다
        Near, // 자리가 있고 첫 시점에서 Range 안이다
        Far,  // 원점에서 Range 안인 것만 감춘다. 자리를 모르면 보인다
    };

    explicit GameRule(Rule given, uint32 slices = 1) noexcept : rule(given), slicePasses(slices) {
    }

    bool Allows(const NetFilterConnection& connection,
                const NetFilterObject& object) const noexcept override {
        {
            const platform::LockGuard lock(gate);
            ++asked;
            if (object.filterData < MaxData) {
                ++askedOf[object.filterData];
            }

            last = object;
        }

        switch (rule) {
        case Rule::Team:
            return object.filterData != 0 && object.filterData == connection.filterData;
        case Rule::Open:
            return isOpen;
        case Rule::Near:
            return object.hasPlace && !connection.views.IsEmpty() &&
                   Distance(object.place, connection.views[0]) <= Range;
        case Rule::Far:
            return !object.hasPlace || object.place.Length() > Range;
        }

        return false;
    }

    uint32 SlicePasses() const noexcept override {
        return slicePasses;
    }

    static constexpr uint32 MaxData = 64;

    Rule rule;
    uint32 slicePasses;
    bool isOpen = false;
    mutable platform::Mutex gate; // 엔진의 worker들이 함께 묻는다
    mutable uint32 asked = 0;
    mutable uint32 askedOf[MaxData] = {};
    mutable NetFilterObject last{};
};

inline Result<void> SetActorFilter(World& world, ObjectHandle actor, NetFilterKind filter,
                                   Name name = {}) noexcept {
    return world.With<Actor>(actor, [filter, name](Actor& value) noexcept {
        return value.SetReplicationFilter(filter, name);
    });
}

inline Result<void> SetActorFilterData(World& world, ObjectHandle actor, uint32 data) noexcept {
    return world.With<Actor>(
        actor, [data](Actor& value) noexcept { return value.SetReplicationFilterData(data); });
}

// RangeBed에 필터를 더한 것이다.
struct FilterRange : RangeBed {
    Name Named(StringView text) noexcept {
        auto name = server.names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    void Add(StringView name, const NetFilter& filter) noexcept {
        CHECK(server.Server().AddFilter(Named(name), filter));
    }

    void Hide(ObjectHandle actor, StringView name) noexcept {
        CHECK(SetActorFilter(world, actor, NetFilterKind::Custom, Named(name)));
    }

    void SetData(ObjectHandle actor, uint32 data) noexcept {
        CHECK(SetActorFilterData(world, actor, data));
    }

    // X축 위의 x에 있고 이 필터를 쓰는 Actor다.
    ObjectHandle SpawnHidden(double x, StringView name, uint32 data = 0,
                             TypeId type = PlacedType()) noexcept {
        const ObjectHandle actor = RangeBed::Spawn(x, false, type);
        Hide(actor, name);
        SetData(actor, data);
        CHECK(server.SetReplicated(actor, true));
        return actor;
    }

    // child의 판정을 judge가 정하는지다.
    bool IsJudgedBy(ObjectHandle child, ObjectHandle judge) noexcept {
        const NetObjectId id = server.Find(judge);
        return !id.IsNull() && server.Server().JudgeOf(server.Find(child)) == id;
    }

    // here와 there가 받는지다.
    bool Reach(ObjectHandle actor, bool isHere, bool isThere) noexcept {
        return Here(actor) == isHere && There(actor) == isThere;
    }
};

} // namespace rocks::net::test
