#pragma once

#include "NetPlacementSource.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <NetBase/NetJobRunner.h>
#include <NetGame/NetTransform.h>
#include <NetReplication/NetListTrim.h>
#include <NetReplication/NetObjectId.h>
#include <NetReplication/NetObjectReference.h>
#include <Object/ObjectRefs.h>
#include <World/ActorPlacement.h>

namespace rocks {
class Actor;
class SceneComponent;
class World;
} // namespace rocks

namespace rocks::net {

class NetInterestSource;
class NetServerReplication;
class NetTransform;

// 서버 World에서 복제하는 Actor의 자리를 NetTransform에 쓴다(Docs/Design/GameNetworking
// 6.28–6.30절). World가 움직였다고 적은 Actor만 읽는다. NetWorldReplication의 한 부분이다. 게임
// 스레드에서만 쓴다.
//
// 딸린 Actor(NetObjectOrigin::companion)의 자리는 처음에만 가고, 붙은 곳이 바뀔 때마다 한 번 더
// 간다(6.59절). 그래서 마지막으로 쓴 붙은 곳을 기억한다.
//
// 읽은 Actor마다 NetInterestSource에도 알린다. 거리로 거르려고만 적은 이동(부모만 움직였고 붙은 채
// 보내는 것)이면 배치를 다시 쓰지 않는다(7.14절).
//
// 사용 예:
//   auto transform = placements.TryCreate(actor); // 등록하기 앞
//   ... replication.Register ...
//   auto started = placements.TryStart(actor, transform.Value());
//   placements.Take();   // 패스마다, 상태를 담기 앞. 받는 연결을 맞추며 새로 없을 때까지
//   placements.Update(); // 꺼낸 것을 쓴다
//   placements.Drop(actor, transform.Value()); // 등록을 푼 뒤
class ROCKS_NETGAME_API NetPlacementWriter {
public:
    // source와 interest는 이것보다 오래 산다.
    NetPlacementWriter(World& world, NetServerReplication& replication,
                       const NetPlacementSource& source, NetInterestSource& interest) noexcept;
    NetPlacementWriter(const NetPlacementWriter&) = delete;
    NetPlacementWriter& operator=(const NetPlacementWriter&) = delete;

    // actor의 NetTransform을 만들고 지금 월드 자리를 쓴다. companion이면 딸린 것으로 등록할
    // Actor다. 실패하면 아무것도 남지 않는다. 오류:
    // World::NewNetObject의 오류, actor를 읽지 못한 오류.
    Result<ObjectHandle> TryCreate(ObjectHandle actor, bool companion = false) noexcept;

    // actor를 등록했다. 다음 Update가 배치를 다시 정한다. 딸린 것이면 모든 복제 필드를 처음에만
    // 보내게 한다. 오류: OutOfMemory. 그러면 등록을 풀고 Drop을 부른다.
    Result<void> TryStart(ObjectHandle actor, ObjectHandle transform) noexcept;

    // 등록을 풀었거나 등록하지 못했다. 더 읽지 않고 transform을 놓는다. actor에 붙은 것들은 다음
    // Update가 다시 정한다. 둘 다 이미 없어도 된다.
    void Drop(ObjectHandle actor, ObjectHandle transform) noexcept;

    // actor의 배치를 다시 정할 일이 생겼다: 필터·소유 연결·그룹·replicateTransform이 바뀌었다.
    // actor의 component와 actor에 붙은 것도 다시 정한다. 메모리가 들지 않는다.
    void MarkChanged(ObjectHandle actor) noexcept;

    // actor에 붙은 다른 Actor를 다시 정하게 한다. 메모리가 들지 않는다.
    void MarkAttachedTo(ObjectHandle actor) noexcept;

    // 조종하는 연결이 등록한 actor의 루트를 스스로 옮기는지다(NetSteppable::MovesRoot). 그동안 그
    // 연결에는 배치와 속도를 처음에만 보낸다. 다른 것에 붙어 있는 동안에는 그대로 보낸다. 끄면 그
    // 연결이 서버의 자리로 돌아가도록 배치를 새것으로 만든다. 메모리가 모자라면 계속 보낸다.
    void SetMovedByController(ObjectHandle actor, bool isMoved) noexcept;

    // 표시된 Actor를 꺼낸다. Update가 쓸 것에 더하고, 이번에 꺼낸 것만 돌려준다. 다음
    // Take나 Update까지 유효하다. 오류: OutOfMemory. 표시는 남는다.
    Result<Span<const MovedActor>> Take() noexcept;

    // Take가 꺼낸 Actor의 배치를 쓴다. 꺼내지 않은 것은 쓰지 않는다. 받는 연결을 아직 맞추지 않은
    // 것이기 때문이다. 앞 패스에 속도가 있던 것은 꺼내지 않았어도 다시 읽는다.
    // areAudiencesFollowed가 거짓이면 받는 연결을 끝까지 맞추지 못한 패스라, 그것도 다음으로
    // 미룬다. 쓰지 못한 것은 다시 표시한다. NetServerReplication::BeginPass 앞에 부른다. 소유
    // 연결이 정해진 뒤여야 한다. 쓸 값을 구하는 일을 jobs로 나눈다. null이면 혼자 한다. 돌려주는
    // 것은 나눠 돈 일의 시간이다.
    NetJobTimes Update(NetJobRunner* jobs = nullptr, bool areAudiencesFollowed = true) noexcept;

    // 복제를 끝내기 직전이다. 마지막 자리를 쓴다. 실패한 것은 마지막으로 쓴 값이 간다.
    void WriteLast(ObjectHandle actor) noexcept;

    // Take가 꺼냈고 Update가 아직 쓰지 않은 것이다.
    Span<const MovedActor> Taken() const noexcept {
        return moved_.View();
    }

    // 등록한 actor의 NetTransform이다. 없으면 null이다.
    ObjectHandle TransformOf(NetObjectId object) const noexcept;

    // 거짓이면 빠른 길을 쓰지 않는다: Update가 모두 한 단계씩 읽고, 움직이기만 한 것도 묶음을 다시
    // 찾는다. 두 길이 같은 값을 쓰는지 시험이 견줄 때 끈다.
    void SetReadsAtOnce(bool atOnce) noexcept {
        readsAtOnce_ = atOnce;
    }

    bool ReadsAtOnce() const noexcept {
        return readsAtOnce_;
    }

    // 빠른 길로 간 횟수다. 부모만 움직여 쓸 것이 없던 것도 센다.
    uint64 WrittenAtOnce() const noexcept {
        return writtenAtOnce_;
    }

    // 속도가 있어 다음 Update가 다시 읽을 것의 수다. 그사이 등록을 푼 것도 센다.
    usize MovingCount() const noexcept {
        return moving_.objects.Size();
    }

    // 한 번에 빌리는 묶음의 수를 줄인다. 시험이 적은 수로 묶음의 끝을 지날 때 쓴다.
    void LimitBlocks(uint32 blocks) noexcept;

    // 등록한 딸린 Actor의 수다.
    usize CompanionCount() const noexcept {
        return links_.Count();
    }

private:
    class CompanionRules;

    // 딸린 Actor가 붙은 곳이다. 배치 필드는 부모를 handle로 적으므로, 부모를 풀었다 다시 등록해
    // 번호만 바뀐 것은 이것으로 안다.
    struct Link {
        NetPlacementMode mode = NetPlacementMode::None;
        NetPlacementTarget target = NetPlacementTarget::Root;
        // 부모이거나, target이 Part면 그 부분이다.
        NetObjectReference parent{};
        uint16 declared = 0;
        Name socket{};
        uint8 absolute = 0;
        bool welded = false;
        // 클라이언트에 없어 월드 자리로 보내는 부모다. 붙이고 떼면 자리가 바뀌므로 다시 보낸다.
        ObjectHandle hidden{};

        bool operator==(const Link&) const noexcept = default;
    };

    // Actor에서 배치에 쓰는 값이다.
    struct ActorState {
        ObjectHandle root{};
        bool follows = false; // ActorReplication::replicateTransform
        Vec3d velocity{};
    };

    // 꺼낸 것 하나를 쓰는 길이다(7.48절).
    enum class Path : uint8 {
        Steps,    // Write가 한 단계씩 읽는다
        Loose,    // 붙지 않았고 자리만 바뀌었다
        Attached, // 붙은 곳은 그대로고 거기에 대한 자리가 바뀌었다
        Carried,  // 붙은 채 부모만 움직였다. 쓸 것이 없다
    };

    // 꺼낸 것 하나에 쓸 값이다. 게임 스레드가 찾은 것에 worker가 길과 자리를 적는다.
    struct Planned {
        NetObjectId object{};
        ObjectHandle root{};
        ObjectHandle transform{};
        // 부모만 움직였어도 속도가 있던 것은 다시 읽는다.
        bool ownMoved = false;
        Transform place{};
        uint8 absolute = 0;
        Path path = Path::Steps;
    };

    // 함께 빌려 한 작업이 읽는 것이다.
    struct Block {
        BorrowBatch<Actor> actors;
        BorrowBatch<SceneComponent> roots;
        BorrowBatch<NetTransform> transforms;
        Planned items[BorrowBatch<Actor>::MaxCount];
        bool isBorrowed = false;
    };

    static constexpr uint32 MaxBlocks = 32;
    static constexpr uint32 BlockSize = BorrowBatch<Actor>::MaxCount;

    // 읽어 둔 것이 아직 맞는지를 가리는 횟수다. World에 적힌 이동과 받는 연결의 변경이다.
    struct Marks {
        uint64 moves = 0;
        uint64 audiences = 0;

        bool operator==(const Marks&) const noexcept = default;
    };

    // 한 패스에 두 번 꺼냈을 수 있는 객체다.
    struct Repeats {
        Array<uint64> bits;
        bool hasAny = false;
        // 적을 메모리가 없었다. 어느 것인지 모른다.
        bool isLost = false;
    };

    // 속도가 있던 객체다. 멈추는 순간에는 이동이 적히지 않으므로 다음 패스에 한 번 더 읽는다.
    struct Moving {
        Array<NetObjectId> objects;
        // 자리의 번호로 찾는다. objects에 든 것이다.
        Array<uint64> bits;
        NetListTrim trim;
    };

    struct WriteRequest {
        ObjectHandle actor{};
        // null이면 아직 등록하지 않았다.
        NetObjectId object{};
        ObjectHandle transform{};
        bool companion = false;
        // MovedActor의 것이다.
        bool teleported = false;
        bool ownMoved = true;
        bool ownTeleported = false;
        // 끝내기 직전이다.
        bool last = false;
        // 이미 읽은 속도다. null이면 읽는다. 게임이 재정의할 수 있어 하나에 한 번만 부른다.
        const Vec3d* velocity = nullptr;
        // null이 아니면 꺼낸 뒤에 더 적힌 순간이동을 여기에 더하고, 이것의 순간이동을 쓴다. 자리는
        // 지금 것을 읽으므로 횟수도 함께 나가야 한다.
        MovedActor* moved = nullptr;
    };

    Marks Now() const noexcept;
    // 꺼낸 것을 적는다. 앞에 꺼낸 것이 아직 있을 때 부른다.
    void NoteRepeats(Span<const MovedActor> moved) noexcept;
    bool IsRepeated(NetObjectId object) const noexcept;
    // count개를 빌릴 묶음을 잡는다. 모자라면 있는 만큼이고, 하나도 없으면 0이다.
    usize ReserveBlocks(usize count) noexcept;
    // 모두 쓰고 거리에 알린다. isAtOnce가 거짓이면 한 단계씩 쓴다. 쓰는 동안 읽어 둔 것을 믿을 수
    // 없게 되면 거짓으로 바꾼다.
    void WriteAll(Span<const MovedActor> moved, NetJobRunner& runner, NetJobTimes& work,
                  bool& isAtOnce) noexcept;
    // 앞 패스에 속도가 있었고 이번에 아직 쓰지 않은 것을 still_에 모은다.
    void CollectStill(bool areAudiencesFollowed) noexcept;
    // moved를 빌려 worker가 읽고, 꺼낸 순서로 쓴다. blocks_의 자리를 넘지 않는다. 쓰는 동안 읽어 둔
    // 것이 옛것이 되었으면 거짓이다. 그때부터는 한 단계씩 썼다.
    bool UpdateBlocks(Span<const MovedActor> moved, NetJobRunner& runner,
                      NetJobTimes& work) noexcept;
    void Borrow(Block& block, Span<const MovedActor> moved) noexcept;
    // 여러 스레드가 서로 다른 block으로 함께 부른다. 빌린 것을 읽기만 하고, 가상 함수와 World의
    // 함수를 부르지 않는다.
    static void Read(Block& block, Span<const MovedActor> moved) noexcept;
    // 하나를 쓰고 거리에 알린다. block이 null이면 한 단계씩 쓴다. 그동안 게임이 무엇을 바꿨으면
    // 거짓이다.
    bool WriteOne(const MovedActor& taken, const Block* block, uint32 index) noexcept;
    // velocity가 있으면 그것을 쓰고, 없으면 Actor::Velocity를 부른다.
    Result<ActorState> ReadActor(ObjectHandle actor, const Vec3d* velocity) const noexcept;
    // isMoving이 참이면 속도가 있다. 멈추는 순간에는 이동이 없으므로 부른 쪽이 다시 표시해야 0이
    // 나간다.
    Result<void> Write(const WriteRequest& request, bool& isMoving) noexcept;
    // 속도가 있다. 다음 패스에 다시 읽게 한다. 적을 메모리가 없으면 움직인 것으로 표시한다.
    void KeepMoving(ObjectHandle actor, NetObjectId object) noexcept;
    // 꺼낸 뒤에 더 적힌 moved.actor의 순간이동을 moved로 옮긴다.
    void TakeLaterTeleport(MovedActor& moved) noexcept;
    // 스스로 움직인 것으로 표시한다. 자리만 바뀐 것이다.
    void MarkMoving(ObjectHandle actor) noexcept;
    // Read가 구한 것을 쓴다(Docs/Design/GameNetworking 7.48절). 거짓이면 아무것도 바꾸지 않았으므로
    // Write를 부른다. Write가 쓸 값과 언제나 같다. 월드 위치를 알면 location에 넣고 hasLocation을
    // 세운다. isMoving은 Write의 것이다. 거짓이어도 속도를 읽었으면 velocity에 있다.
    bool WriteAtOnce(const MovedActor& moved, NetObjectId object, const Block& block, uint32 index,
                     Vec3d& location, bool& hasLocation, bool& isMoving,
                     Optional<Vec3d>& velocity) noexcept;
    // 배치를 쓰거나 거리를 재는 데 필요한 이동을 적게 한다. 둘 가운데 넓은 쪽이다. 이 뒤에 월드
    // 자리를 읽어야 부모의 다음 이동을 적는다.
    Result<void> Track(ObjectHandle actor, NetObjectId object, bool followsParent) noexcept;
    // next의 모드와 자리를 채운다. 끝낼 때 붙어 있으면 world에 월드 자리를 넣고 hasWorld를 세운다.
    // 부모의 이동을 볼지도 여기서 정한다.
    Result<void> ReadRoot(ObjectHandle actor, NetObjectId object, ObjectHandle root, bool follows,
                          bool last, NetPlacement& next, Transform& world, bool& hasWorld) noexcept;
    // 딸린 Actor의 것이다. 바로 위의 것을 가리킬 수 없으면 더 위로 가며 찾는다.
    Result<void> ReadCompanion(ObjectHandle actor, NetObjectId object, ObjectHandle root, bool last,
                               NetPlacement& next, Transform& world, bool& hasWorld) noexcept;
    // parent는 루트가 지금 붙은 component다. 없으면 null이다.
    Link LinkOf(const NetPlacement& placement, ObjectHandle parent) const noexcept;
    // 붙은 곳이 앞에 쓴 known과 다르면 next를 다시 놓을 배치로 만들고 한 번 더 보내게 한다. 오류:
    // OutOfMemory(next는 그대로다).
    Result<void> Relink(ObjectHandle transform, const Link& known, const Link& link,
                        NetPlacement& next) noexcept;
    // 모든 복제 필드를 처음에만 보내게 한다.
    Result<void> SendAllOnlyFirst(ObjectHandle object) noexcept;
    // root가 붙은 socket의 이름을 정한다. 보낼 수 없으면 거짓이고 한 번 알린다. 오류: OutOfMemory.
    Result<bool> FindSocket(ObjectHandle actor, ObjectHandle link, Name& name) noexcept;
    // 위치를 복제하지 않도록 저장된, 레벨에 놓인 Actor인지다. 받는 쪽도 저장된 자리에 두므로 켤
    // 때까지 자리를 보내지 않는다.
    bool IsKeptInPlace(ObjectHandle actor) const noexcept;
    void FindFields(ObjectHandle transform) noexcept;
    // placement를 쓸 actor의 배치와 속도를 누구에게 처음에만 보낼지 정한다.
    Result<void> LimitSends(ObjectHandle actor, ObjectHandle transform,
                            const NetPlacement& placement) noexcept;
    // component에 붙은 것을 상대 값으로 보낼 수 있는지와 그 대상이다.
    NetAttachment FindAttachment(ObjectHandle actor, NetObjectId object,
                                 ObjectHandle component) noexcept;
    // 보낸 배치를 따라 parent에서 위로 가면 actor가 나오는지다. 서로의 다른 component에 붙은
    // Actor는 World에서는 고리가 아니지만, 받는 쪽은 서로가 먼저 생기기를 기다린다.
    bool WaitsFor(ObjectHandle parent, ObjectHandle actor) noexcept;

    World& world_;
    NetServerReplication& replication_;
    const NetPlacementSource& source_;
    NetInterestSource& interest_;
    bool readsAtOnce_ = true;
    uint64 writtenAtOnce_ = 0;
    // 꺼냈고 아직 쓰지 않은 것이다.
    Array<MovedActor> moved_;
    // World가 채우는 자리다. moved_가 비어 있었으면 둘을 바꾼다.
    Array<MovedActor> taken_;
    // Update가 지금 쓰는 것이다. 그 안에서 게임이 복제를 끄면 Take가 불려 moved_가 바뀐다.
    Array<MovedActor> writing_;
    NetListTrim movedTrim_;
    // moved_와 writing_의 것이다.
    Repeats repeats_;
    Repeats writingRepeats_;
    // 앞 패스에 속도가 있던 것과 이번 패스에 있는 것이다.
    Moving moving_;
    Moving nextMoving_;
    // 이번 Update가 쓰려 한 것이다. moving_의 것은 모두 적을 자리가 있다.
    Array<uint64> written_;
    // 이동이 적히지 않았지만 다시 읽을 것이다.
    Array<MovedActor> still_;
    NetListTrim stillTrim_;
    // 마지막으로 성공한 Take가 끝난 때다.
    Marks takenMarks_{};
    // 늘기만 하고 MaxBlocks를 넘지 않는다.
    Array<UniquePtr<Block>> blocks_;
    uint32 maxBlocks_ = MaxBlocks;
    // SendAllOnlyFirst가 쓰는 자리다.
    Array<Guid> fields_;
    // 등록한 딸린 Actor마다 마지막으로 쓴 붙은 곳이다.
    HashMap<ObjectHandle, Link> links_;
    // 조종하는 연결이 루트를 옮기는 것이다.
    HashMap<ObjectHandle, bool> selfMoved_;
    // 이 Actor가 바뀌지 않아도 다음 Update가 다시 정할 것이다.
    Array<ObjectHandle> recheck_;
    // NetTransform의 placement와 velocity다.
    Guid firstFields_[2]{};
    // 한 번 알린 타입이다.
    Array<TypeId> toldUnreachable_;
    Array<TypeId> toldInvalid_;
    Array<TypeId> toldSocket_;
    // 붙은 채 보낼 수 없다고 알린 prefab이다.
    Array<Guid> toldLoose_;
};

} // namespace rocks::net
