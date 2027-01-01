#pragma once

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <NetReplication/NetObjectId.h>
#include <NetReplication/NetServerLevelId.h>
#include <Object/ObjectHandle.h>
#include <Meta/TypeSchema.h>
#include <World/ActorPlacement.h>

namespace rocks {
class World;
struct ActorReplication;
} // namespace rocks

namespace rocks::net {

class NetServerReplication;

// 거리로 거르는 데 쓰는 것을 World에서 읽어 NetInterest에 넣는다: 반경, 함께 다니는 묶음, 자리
// (Docs/Design/GameNetworking 7.14·7.15절). NetWorldReplication의 한 부분이고 게임 스레드에서만
// 쓴다. Custom 객체의 자리와, 그 판정을 빌려 오는 곳도 적는다(7.26절). 나머지에는 반경만 적는다.
//
// 사용 예(한 패스):
//   source.MarkUngrouped();                           // 움직인 Actor를 꺼내기 앞
//   auto followed = source.FollowRoot(actor, object); // 꺼낸 Actor마다, 배치를 쓰기 앞
//   source.NoteMoved(moved, object);                  // 배치를 쓴 뒤
//   source.Finish();                                  // 모두 쓴 뒤, 판정 앞
class NetInterestSource {
public:
    // 묶음을 다시 정한 결과다.
    struct Followed {
        bool isChanged = false;
        // 이것도 이제 뿌리가 되었다. 거기에 붙은 것이 옛 묶음에 남아 있을 수 있다. 없으면 null이다.
        ObjectHandle newRoot{};
    };

    NetInterestSource(World& world, NetServerReplication& replication) noexcept;
    NetInterestSource(const NetInterestSource&) = delete;
    NetInterestSource& operator=(const NetInterestSource&) = delete;

    // 등록했거나 설정이 바뀌었다. 반경과 보내는 주기를 적는다. 쓸 수 없는 cullDistance나 priority면
    // 앞의 값을 두고 타입마다 한 번 알린다. 앞의 값이 없으면(isNew) 기본값이다.
    void ApplySettings(ObjectHandle actor, NetObjectId object, const ActorReplication& settings,
                       bool isNew) noexcept;

    // 뿌리가 없어져 묶음을 잃은 Actor를 World에 움직인 것으로 적는다. 다시 꺼내 묶음을 구한다.
    void MarkUngrouped() noexcept;

    // 스스로 복제하는 actor나, 따를 것이 없는 딸린 것의 묶음을 붙은 곳에서 다시 구한다. Custom이면
    // 판정을 빌려 오는 곳이다.
    Followed FollowRoot(ObjectHandle actor, NetObjectId object) noexcept;
    // FollowRoot를 불러도 바뀔 것이 없는지다. 부르는 것만큼 든다. 디버그 빌드의 확인에 쓴다.
    bool IsFollowing(ObjectHandle actor, NetObjectId object) const noexcept;
    // 딸린 것을 leader의 묶음에 넣는다. leader의 묶음이 아직 없으면 그대로 둔다.
    Followed FollowLeader(NetObjectId object, NetObjectId leader) noexcept;
    // FollowLeader를 불러도 바뀔 것이 없는지다. 디버그 빌드의 확인에 쓴다.
    bool IsFollowingLeader(NetObjectId object, NetObjectId leader) const noexcept;

    // 배치에 필요 없어도 부모의 이동까지 보아야 하는지다. 묶음을 정한 뒤에 부른다.
    bool NeedsParentMoves(ObjectHandle actor, NetObjectId object) const noexcept;

    // actor가 움직였다. 월드 자리를 읽어 적는다. 묶음의 구성원이면 Finish가 거리와 함께 읽는다.
    // ActorTransformTracking::WithParent의 다음 이동은 읽은 뒤에야 적히므로, 추적을 바꾼 뒤에
    // 부른다. known은 이미 읽은 루트의 월드 위치다. null이면 읽는다.
    void NoteMoved(const MovedActor& moved, NetObjectId object,
                   const Vec3d* known = nullptr) noexcept;

    // 새로 뿌리가 된 것의 자리와 구성원의 거리를 읽는다. 셀이 필요한 뿌리의 발밑의 셀도 찾는다.
    // 메모리가 없어 찾지 못한 것은 다음 패스에 다시 찾는다.
    void Finish() noexcept;

    // NetPlacementWriter::SetReadsAtOnce와 같다.
    void SetReadsAtOnce(bool atOnce) noexcept {
        readsAtOnce_ = atOnce;
    }

    // 묶음의 구성원(뿌리가 아닌 것)의 월드 자리를 읽으려 한 횟수다. 시험이 센다.
    uint64 MembersRead() const noexcept {
        return membersRead_;
    }

private:
    // 구성원의 거리를 재는 뿌리다. center가 없으면 읽지 못한 것이다.
    struct Hub {
        uint32 root = 0;
        Optional<Vec3d> center;
    };

    bool IsSpatial(NetObjectId object) const noexcept;
    ObjectHandle ActorAt(uint32 index) const noexcept;
    // component가 따라가는 것 가운데 처음 만나는 Actor의 루트로 component를 옮긴다. 그 Actor가
    // 스스로 복제하면 그 객체이고, 없거나 아니면 null이다.
    NetObjectId Climb(ObjectHandle& component) const noexcept;
    uint32 FindRoot(ObjectHandle actor, NetObjectId object) const noexcept;
    // 스스로 정하는 Custom인지다. 빌려 오는 것의 자리는 쓰지 않는다.
    bool IsJudge(NetObjectId object) const noexcept;
    Followed Follow(uint32 index, uint32 root) noexcept;
    // actor의 루트의 월드 위치다. known이 있으면 그 값이다.
    Result<Vec3d> PlaceOf(ObjectHandle actor, const Vec3d* known) const noexcept;
    void Place(ObjectHandle actor, uint32 index, bool isTeleport, const Vec3d* known) noexcept;
    // 셀 수 없는 자리로 갔다고 타입마다 한 번 알린다.
    void TellLost(ObjectHandle actor) noexcept;
    // roots[i]의 구성원 members[i]의 자리를 읽어 적고 거리를 다시 잰다. 함께 빌릴 수 있는 만큼이다.
    void Measure(Span<const uint32> members, Span<const uint32> roots, Hub& hub) noexcept;
    // actor는 member의 것이다. place가 없으면 읽지 못한 것이다.
    void MeasureMember(ObjectHandle actor, uint32 member, const Optional<Vec3d>& place,
                       const Hub& hub) noexcept;
    void PlaceCustom(ObjectHandle actor, NetObjectId object, bool isTeleport,
                     const Vec3d* known) noexcept;
    // 이 타입을 처음 알리는 것이면 참이다.
    bool IsFirst(Array<TypeId>& told, ObjectHandle actor) const noexcept;
    // 쓸 수 있는 값인지다. 아니면 타입마다 한 번 알린다. what은 "cull distance" 같은 이름이다.
    bool CheckSetting(ObjectHandle actor, float value, StringView what,
                      Array<TypeId>& told) const noexcept;
    void SetRange(ObjectHandle actor, NetObjectId object, const ActorReplication& settings,
                  bool isNew) noexcept;
    void SetSchedule(ObjectHandle actor, NetObjectId object,
                     const ActorReplication& settings) noexcept;

    void FindCells(uint32 root) noexcept;

    World& world_;
    NetServerReplication& replication_;
    bool readsAtOnce_ = true;
    uint64 membersRead_ = 0;
    // FindCells가 잠시 쓴다.
    Array<ObjectHandle> cellLevels_;
    Array<NetServerLevelId> cells_;
    // 한 번 알린 타입이다.
    Array<TypeId> toldRange_;
    Array<TypeId> toldPriority_;
    Array<TypeId> toldLost_;
    Array<TypeId> toldEverywhere_;
};

} // namespace rocks::net
