#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

class NetServerReplication;

// 게임이 정한 의존(NetHost::AddDependency)을 Actor로 적어 두고, 둘 다 등록되어 있는 동안
// NetInterest에 넘긴다(Docs/Design/GameNetworking 7.28절). NetWorldReplication의 한 부분이고 게임
// 스레드에서만 쓴다. 등록하지 않은 Actor의 것도 적는다. 등록이 풀리면 NetInterest는 저절로 잊고,
// 다시 등록하면 여기의 것을 다시 넘긴다.
//
// 사용 예:
//   dependencies.TryAdd(controller, partyMember);
//   dependencies.NoteRegistered(partyMember); // 등록할 때마다
//   dependencies.NoteEnded(partyMember);      // Actor가 끝날 때
//   dependencies.Advance();                   // 송신마다, 못 넘긴 것을 다시
class NetActorDependencies {
public:
    NetActorDependencies(World& world, NetServerReplication& replication) noexcept;

    // 이미 있으면 그대로 성공이다. 오류: 어느 쪽이든 없거나 파괴를 요청한 Actor면 NotFound, 둘이
    // 같으면 InvalidArgument, source의 것이 NetMaxInterestTargets개를 넘으면 CapacityExceeded,
    // OutOfMemory. 실패하면 아무것도 바뀌지 않는다.
    ROCKS_NETGAME_API Result<void> TryAdd(ObjectHandle source, ObjectHandle target) noexcept;
    // 없으면 아무것도 하지 않는다.
    ROCKS_NETGAME_API void Remove(ObjectHandle source, ObjectHandle target) noexcept;

    // actor를 등록했다. 메모리가 없으면 Advance가 다시 한다.
    void NoteRegistered(ObjectHandle actor) noexcept;
    // actor가 든 것을 모두 지운다.
    void NoteEnded(ObjectHandle actor) noexcept;
    void Advance() noexcept;

    // 적어 둔 것의 수다.
    usize Count() const noexcept {
        return count_;
    }

private:
    using Actors = Array<ObjectHandle>;
    using Links = HashMap<ObjectHandle, Actors>;

    static Result<void> TryLink(Links& links, ObjectHandle from, ObjectHandle to) noexcept;
    static void Unlink(Links& links, ObjectHandle from, ObjectHandle to) noexcept;

    bool IsUsable(ObjectHandle actor) const noexcept;
    // 시작하기 전에 없어진 Actor에는 알림이 오지 않는다. source의 것만, 또는 모두에서 지운다.
    void ForgetGoneOf(ObjectHandle source) noexcept;
    void ForgetGone() noexcept;
    // 둘 다 등록되어 있으면 넘긴다.
    void Pass(ObjectHandle source, ObjectHandle target) noexcept;

    World& world_;
    NetServerReplication& replication_;
    Links targets_; // source에서 target으로
    Links sources_; // target에서 source로
    usize count_ = 0;
    // 이보다 많아지면 없어진 Actor의 것을 지운다.
    usize forgetAt_ = 64;
    // 메모리가 없어 넘기지 못한 것이 있다.
    bool isBehind_ = false;
};

} // namespace rocks::net
