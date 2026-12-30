#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::net {

// 복제 그룹 수의 절대 상한이다.
inline constexpr uint32 NetMaxGroups = 65'536;

// 복제 그룹의 번호다. 없앤 그룹의 자리를 다시 써도 옛 번호와 겹치지 않는다. 0은 null이다.
struct NetGroupId {
    uint32 value = 0;

    constexpr bool IsNull() const noexcept {
        return value == 0;
    }

    friend constexpr bool operator==(NetGroupId, NetGroupId) noexcept = default;
};

// 연결을 이름으로 묶은 무리들이다(팀, 파티, 관전자 — Docs/Design/GameNetworking 6.10절). 누가
// 들었는지와 어느 객체가 쓰는지를 안다. NetServerReplication이 갖고 있고, 밖에서는 그 함수를 쓴다.
class NetGroupSet {
public:
    ROCKS_NETREPLICATION_API NetGroupSet() noexcept;
    NetGroupSet(const NetGroupSet&) = delete;
    NetGroupSet& operator=(const NetGroupSet&) = delete;

    // 오류: 빈 이름이면 InvalidArgument, 이미 있으면 AlreadyExists, limit개를 넘으면
    // CapacityExceeded, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<NetGroupId> TryAdd(StringView name, uint32 limit) noexcept;

    // 오류: 옛 번호면 InvalidArgument, 쓰는 객체가 있으면 Busy(없애면 숨긴 객체가 모두에게 보일 수
    // 있다).
    ROCKS_NETREPLICATION_API Result<void> Remove(NetGroupId group) noexcept;

    // 없으면 null이다.
    ROCKS_NETREPLICATION_API NetGroupId Find(StringView name) const noexcept;

    ROCKS_NETREPLICATION_API bool Contains(NetGroupId group) const noexcept;

    // null이거나 옛 번호면 비어 있다. 그룹을 더하거나 뺄 때까지 유효하다.
    ROCKS_NETREPLICATION_API StringView Name(NetGroupId group) const noexcept;

    // null이거나 옛 번호면 거짓이다.
    ROCKS_NETREPLICATION_API bool IsMember(NetGroupId group, uint32 connection) const noexcept;

    // 빼는 것은 실패하지 않는다. 오류: 옛 번호면 InvalidArgument, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> SetMember(NetGroupId group, uint32 connection,
                                                    bool member) noexcept;

    ROCKS_NETREPLICATION_API void RemoveConnection(uint32 connection) noexcept;

    // 그룹을 쓰는 객체의 자리다. 한 객체는 한 번만 든다. 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> TryAddUser(NetGroupId group, uint32 object) noexcept;
    ROCKS_NETREPLICATION_API void RemoveUser(NetGroupId group, uint32 object) noexcept;

    // 다음 TryAddUser나 RemoveUser까지 유효하다. 옛 번호로 부르지 않는다.
    ROCKS_NETREPLICATION_API const HashSet<uint32>& Users(NetGroupId group) const noexcept;

private:
    struct Group {
        Group() noexcept;

        String name; // 비었으면 빈 자리다
        // 연결 번호마다 bit 하나다.
        Array<uint64> members;
        HashSet<uint32> users;
        uint16 generation = 0;
    };

    const Group* At(NetGroupId group) const noexcept;
    Group* At(NetGroupId group) noexcept;

    Array<Group> groups_;
};

} // namespace rocks::net
