#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class LineBatcher;
class SmartObjectSubsystem;
class World;

namespace detail {

// 시험용 Actor 하나를 돌리는 상태다(Docs/Design/SmartObject 8.7절).
struct SmartObjectTestRun {
    // 돌린 시험과 그때의 RunRequests다.
    struct Test {
        friend bool operator==(const Test&, const Test&) noexcept = default;

        ObjectHandle object;
        uint32 requests = 0;
    };

    SmartObjectTestRun(Allocator& allocator, ObjectHandle owner) noexcept
        : actor(owner), tests(allocator), read(allocator) {
    }

    // Actor의 값을 읽는다. Actor가 없거나 곧 파괴되면 거짓이다. 시험의 목록을 읽지 못하면
    // readable이 거짓이고, 다음 frame에 다시 읽는다.
    bool Read(World& world) noexcept;
    // 다시 돌 까닭이 있으면 시험을 모두 돌린다.
    void Update(World& world, SmartObjectSubsystem& objects) noexcept;
    // 결과를 버린다. 결과가 없으면 아무 일도 하지 않는다.
    void Reset(World& world) noexcept;
    void Draw(World& world, SmartObjectSubsystem& objects, LineBatcher& out) const noexcept;

    ObjectHandle actor;
    Array<Test> tests;
    // Read가 읽은 지금 값이다.
    Array<Test> read;
    Transform transform;
    Transform ranAt;
    uint64 ranLayout = 0;
    bool runEveryFrame = false;
    bool runsObjects = false;
    bool runInGame = false;
    // 시험이 결과를 가지고 있다.
    bool ran = false;
    bool closed = false;
    bool readable = false;
    // 시험을 읽지 못했다고 알렸다.
    bool reported = false;
};

} // namespace detail

} // namespace rocks
