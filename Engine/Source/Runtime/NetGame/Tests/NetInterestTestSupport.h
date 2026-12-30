#pragma once

#include "NetPlacementTestSupport.h"

#include <NetReplication/NetInterest.h>

// 거리로 거르는 Actor를 시험하는 도구다(Docs/Design/GameNetworking 7.14–7.16절).
namespace rocks::net::test {

inline constexpr double Range = 1'000.0;
inline constexpr double Away = 100'000.0;

TypeId PlacedType() noexcept;

// ActorReplication::cullDistance다. 확인하지 않고 적는다.
void WriteCullDistance(World& world, ObjectHandle actor, float distance) noexcept;

// World 하나에 연결 둘이 있다. here는 원점을, there는 Away를 본다. 한 패스가 100 ms라 모든 패스가
// 전체 판정이고, 멀어진 것은 셋째 패스에 나간다.
struct RangeBed {
    RangeBed() noexcept;

    NetInterest& Interest() noexcept {
        return server.Server().Interest();
    }

    void LookFrom(uint32 connection, double x) noexcept;

    // 반경이 Range인 Spatial Actor다. 루트가 있으면 X축 위의 x에 둔다. 거짓이면 복제하지 않는다.
    ObjectHandle Spawn(double x, bool replicated = true, TypeId type = PlacedType()) noexcept;
    // 반경을 정하고 복제를 켠다.
    void Share(ObjectHandle actor, float range = static_cast<float>(Range)) noexcept;
    void SetRange(ObjectHandle actor, float range) noexcept;

    void Pass(uint32 count = 1) noexcept;

    bool Here(ObjectHandle actor) noexcept {
        return server.Reaches(here, actor);
    }

    bool There(ObjectHandle actor) noexcept {
        return server.Reaches(there, actor);
    }

    // child의 묶음의 뿌리가 root인지다.
    bool IsWith(ObjectHandle child, ObjectHandle root) noexcept;

    ServerWorld server;
    GameLogCounter logs{server.allocator};
    World& world;
    uint32 here = 0;
    uint32 there = 0;
};

} // namespace rocks::net::test
