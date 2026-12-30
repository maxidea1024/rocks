#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetJobRunner.h>
#include <NetReplication/NetInterest.h>
#include <Platform/Atomics.h>

namespace rocks::net::test {

// NetInterest를 부르는 쪽(NetServerReplication과 NetGame)의 대역이다. 묶음의 뿌리와 구성원의 거리를
// 시험의 붙은 관계에서 구해 넘기고, 표시된 것만 옮겨 적어 표시가 빠지지 않는지 본다.
class InterestRig final : public NetInterestGates {
public:
    static constexpr uint32 MaxObjects = 1'100;
    static constexpr uint32 MaxConnections = 12;

    explicit InterestRig(uint32 objects = 64, uint32 connections = 1) noexcept;

    // 자리에 새 객체를 둔다. 반경의 기본값은 1,000이다.
    void Spawn(uint32 index, double x, double range = 1'000.0) noexcept;
    void SpawnAlways(uint32 index) noexcept;
    void Kill(uint32 index) noexcept;
    void Attach(uint32 index, uint32 parent) noexcept;
    void Move(uint32 index, const Vec3d& place, bool isTeleport = false) noexcept;

    void Move(uint32 index, double x, bool isTeleport = false) noexcept {
        Move(index, Vec3d{x, 0.0, 0.0}, isTeleport);
    }

    // 지금 받는 연결에 물려준다.
    void SetSpatial(uint32 index, bool isSpatial) noexcept;
    void View(uint32 connection, double x) noexcept;
    // 같은 번호로 새 접속이 온다.
    void Reconnect(uint32 connection) noexcept;

    // 뿌리가 달라진 것을 넘긴다. backward면 번호를 거꾸로 돈다.
    void SyncRoots(bool backward = false) noexcept;
    void Pass(uint32 count = 1) noexcept;

    // 표시만 보고 옮겨 적은 것이다. Pass의 끝에 NetInterest의 것과 같은지 본다.
    bool Receives(uint32 connection, uint32 index) const noexcept {
        return applied[connection][index];
    }

    bool IsOpen(uint32 connection, uint32 object) const noexcept override {
        return !closed[connection][object];
    }

    bool HasCells(uint32 connection, uint32 root, bool isKept) const noexcept override {
        platform::AtomicFetchAdd(&cellQuestions, 1u);
        return !missing[connection][root] || (isKept && waiting[connection]);
    }

    NetInterest interest;
    // 있으면 Pass가 연결마다의 판정을 이것의 작업으로 나눈다.
    NetJobRunner* judges = nullptr;
    mutable uint32 cellQuestions = 0;
    uint32 objects = 0;
    uint32 connections = 0;
    double tickMs = 100.0;
    // 참이면 쓰지 않는 자리를 놓지 않는다. 결과는 같아야 한다.
    bool keepsPages = false;
    uint64 nowMs = 65'000; // 때의 16 bit가 곧 한 바퀴를 돈다
    // 거짓이면 시험이 SetViews를 직접 부른다.
    bool hasView[MaxConnections + 1] = {};
    Vec3d views[MaxConnections + 1][4];
    uint32 viewCount[MaxConnections + 1] = {};
    bool isLive[MaxObjects] = {};
    bool isSpatial[MaxObjects] = {};
    uint32 parent[MaxObjects] = {};
    Vec3d place[MaxObjects];
    bool isTeleport[MaxObjects] = {};
    // 움직인 것과 새로 뿌리가 된 것만 자리를 넘긴다.
    bool isPlaceDue[MaxObjects] = {};
    // 뿌리를 구해야 한다. 이것이 아닌데 묶음이 없으면 알림이 빠진 것이다.
    bool isRootDue[MaxObjects] = {};
    // 메모리가 없어 묶음을 구하지 못한 것이다.
    bool isRootLost[MaxObjects] = {};
    bool closed[MaxConnections + 1][MaxObjects] = {};
    bool missing[MaxConnections + 1][MaxObjects] = {};
    bool waiting[MaxConnections + 1] = {};
    bool applied[MaxConnections + 1][MaxObjects] = {};
};

} // namespace rocks::net::test
