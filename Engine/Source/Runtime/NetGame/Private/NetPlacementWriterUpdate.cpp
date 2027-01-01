#include "NetInterestSource.h"
#include "NetPlacementWriter.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <NetGame/NetTransform.generated.h>
#include <NetReplication/NetCapacity.h>
#include <NetReplication/NetServerReplication.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 꺼낸 것을 쓰는 세 걸음이다(Docs/Design/GameNetworking 7.48절): 게임 스레드가 빌리고, worker가
// 읽어 쓸 값을 구하고, 게임 스레드가 꺼낸 순서로 쓴다.
namespace rocks::net {

namespace {

constexpr uint32 WordBits = 64;

// bits가 늘 때마다 다시 잡지 않게 객체 4,096개씩 늘린다.
usize WordsFor(NetObjectId object) noexcept {
    constexpr usize GrowthWords = 64;
    return (object.Index() / WordBits / GrowthWords + 1) * GrowthWords;
}

uint64 MaskOf(NetObjectId object) noexcept {
    return uint64{1} << (object.Index() % WordBits);
}

// 자리가 없으면 거짓이다.
bool IsMarked(const Array<uint64>& bits, NetObjectId object) noexcept {
    const usize word = object.Index() / WordBits;
    return word < bits.Size() && (bits[word] & MaskOf(object)) != 0;
}

void Mark(Array<uint64>& bits, NetObjectId object) noexcept {
    if (const usize word = object.Index() / WordBits; word < bits.Size()) {
        bits[word] |= MaskOf(object);
    }
}

void ClearAll(Array<uint64>& bits) noexcept {
    for (uint64& word : bits) {
        word = 0;
    }
}

template <typename T>
void Exchange(T& left, T& right) noexcept {
    T kept(Move(left));
    left = Move(right);
    right = Move(kept);
}

} // namespace

NetPlacementWriter::Marks NetPlacementWriter::Now() const noexcept {
    return Marks{.moves = world_.MoveMarks(), .audiences = replication_.AudienceMarks()};
}

void NetPlacementWriter::LimitBlocks(uint32 blocks) noexcept {
    maxBlocks_ = math::Clamp(blocks, 1u, MaxBlocks);
}

void NetPlacementWriter::NoteRepeats(Span<const MovedActor> moved) noexcept {
    for (const MovedActor& entry : moved) {
        const NetObjectId object = replication_.Find(entry.actor);
        if (object.IsNull()) {
            continue;
        }

        if (!NetTryGrowTo(repeats_.bits, WordsFor(object))) {
            repeats_.isLost = true;
            return;
        }

        Mark(repeats_.bits, object);
        repeats_.hasAny = true;
    }
}

bool NetPlacementWriter::IsRepeated(NetObjectId object) const noexcept {
    return IsMarked(writingRepeats_.bits, object);
}

void NetPlacementWriter::KeepMoving(ObjectHandle actor, NetObjectId object) noexcept {
    if (IsMarked(nextMoving_.bits, object)) {
        return;
    }

    // 썼는지를 적을 자리도 함께 잡는다. 그래서 moving_의 것은 언제나 적을 수 있다.
    const usize words = WordsFor(object);
    if (!NetTryGrowTo(written_, words) || !NetTryGrowTo(nextMoving_.bits, words) ||
        !nextMoving_.objects.TryPushBack(object)) {
        MarkMoving(actor);
        return;
    }

    Mark(nextMoving_.bits, object);
}

void NetPlacementWriter::TakeLaterTeleport(MovedActor& moved) noexcept {
    const MovedActor later = world_.TakeActorTeleport(moved.actor);
    moved.teleported = moved.teleported || later.teleported;
    moved.ownTeleported = moved.ownTeleported || later.ownTeleported;
    // Update 안에서 꺼낸 것이다. 거의 언제나 비어 있다.
    for (MovedActor& taken : moved_) {
        if (taken.actor == moved.actor) {
            moved.teleported = moved.teleported || taken.teleported;
            moved.ownTeleported = moved.ownTeleported || taken.ownTeleported;
            taken.teleported = false;
            taken.ownTeleported = false;
        }
    }
}

void NetPlacementWriter::CollectStill(bool areAudiencesFollowed) noexcept {
    for (const NetObjectId object : moving_.objects) {
        const Span<const NetObjectPart> parts = replication_.Parts(object);
        if (parts.IsEmpty() || IsMarked(written_, object)) {
            continue; // 등록을 풀었거나 이미 썼다
        }

        const ObjectHandle actor = parts[0].object;
        if (!areAudiencesFollowed) {
            KeepMoving(actor, object);
        } else if (!still_.TryPushBack(MovedActor{.actor = actor, .ownMoved = true})) {
            MarkMoving(actor);
        }
    }
}

usize NetPlacementWriter::ReserveBlocks(usize count) noexcept {
    const usize wanted = math::Min((count + BlockSize - 1) / BlockSize, usize{maxBlocks_});
    while (blocks_.Size() < wanted) {
        auto block = UniquePtr<Block>::TryMake(NetAllocator());
        if (!block || !blocks_.TryPushBack(Move(block.Value()))) {
            break;
        }
    }

    return math::Min(blocks_.Size(), wanted);
}

NetJobTimes NetPlacementWriter::Update(NetJobRunner* jobs, bool areAudiencesFollowed) noexcept {
    ROCKS_ASSERT(writing_.IsEmpty());
    Exchange(moved_, writing_);
    Exchange(repeats_, writingRepeats_);
    NetJobRunner alone;
    NetJobRunner& runner = jobs != nullptr ? *jobs : alone;
    NetJobTimes work;
    {
        // 빌린 주소는 이 문맥에서만 쓴다.
        const ObjectAccessScope scope(world_.Access());
        // 꺼낸 뒤로 무엇이 바뀌었으면 읽어 둔 표시를 믿을 수 없다.
        bool isAtOnce = readsAtOnce_ && !writingRepeats_.isLost && takenMarks_ == Now();
        WriteAll(writing_.View(), runner, work, isAtOnce);
        // 속도가 있던 것은 이동이 적히지 않았어도 다시 읽는다. 멈췄으면 0이 나가야 한다.
        CollectStill(areAudiencesFollowed);
        WriteAll(still_.View(), runner, work, isAtOnce);
    }

    const usize still = still_.Size();
    still_.Clear();
    stillTrim_.EndPass(still, still_);
    // 목록 둘이 번갈아 비므로 저마다 센다.
    const usize wasMoving = moving_.objects.Size();
    moving_.objects.Clear();
    moving_.trim.EndPass(wasMoving, moving_.objects);
    ClearAll(moving_.bits);
    ClearAll(written_);
    Exchange(moving_, nextMoving_);
    const usize used = writing_.Size();
    writing_.Clear();
    taken_.Clear();
    if (writingRepeats_.hasAny) {
        ClearAll(writingRepeats_.bits);
    }

    writingRepeats_.hasAny = false;
    writingRepeats_.isLost = false;
    // 도중에 꺼낸 것은 다음 Update가 쓴다. 없으면 자리를 돌려놓아 큰 목록이 셋이 되지 않게 한다.
    if (moved_.IsEmpty()) {
        Exchange(moved_, writing_);
        Exchange(repeats_, writingRepeats_);
        movedTrim_.EndPass(used, moved_, taken_);
    } else {
        movedTrim_.EndPass(used, writing_, taken_);
    }

    return work;
}

void NetPlacementWriter::WriteAll(Span<const MovedActor> moved, NetJobRunner& runner,
                                  NetJobTimes& work, bool& isAtOnce) noexcept {
    const usize blocks = isAtOnce ? ReserveBlocks(moved.Size()) : 0;
    usize from = 0;
    while (blocks != 0 && isAtOnce && from < moved.Size()) {
        const Span<const MovedActor> part = moved.Mid(from, blocks * BlockSize);
        isAtOnce = UpdateBlocks(part, runner, work);
        from += part.Size();
    }

    for (; from < moved.Size(); ++from) {
        isAtOnce = WriteOne(moved[from], nullptr, 0) && isAtOnce;
    }
}

bool NetPlacementWriter::UpdateBlocks(Span<const MovedActor> moved, NetJobRunner& runner,
                                      NetJobTimes& work) noexcept {
    const usize count = (moved.Size() + BlockSize - 1) / BlockSize;
    for (usize at = 0; at < count; ++at) {
        Borrow(*blocks_[at], moved.Mid(at * BlockSize, BlockSize));
    }

    runner.Run(count, [this, moved](usize at, uint32) noexcept {
        Read(*blocks_[at], moved.Mid(at * BlockSize, BlockSize));
    });
    const NetJobTimes& times = runner.LastTimes();
    work.workNs += times.workNs;
    work.workers = math::Max(work.workers, times.workers);
    work.repaired += times.repaired;

    bool isAtOnce = true;
    for (usize index = 0; index < moved.Size(); ++index) {
        const Block* const block = isAtOnce ? blocks_[index / BlockSize].Get() : nullptr;
        isAtOnce =
            WriteOne(moved[index], block, static_cast<uint32>(index % BlockSize)) && isAtOnce;
    }

    for (usize at = 0; at < count; ++at) {
        Block& block = *blocks_[at];
        block.actors.Reset();
        block.roots.Reset();
        block.transforms.Reset();
    }

    return isAtOnce;
}

void NetPlacementWriter::Borrow(Block& block, Span<const MovedActor> moved) noexcept {
    const auto count = static_cast<uint32>(moved.Size());
    ObjectHandle handles[BlockSize];
    ObjectHandle roots[BlockSize];
    ObjectHandle transforms[BlockSize];
    for (uint32 index = 0; index < count; ++index) {
        const MovedActor& entry = moved[index];
        const NetObjectId object = replication_.Find(entry.actor);
        block.items[index] =
            Planned{.object = object, .ownMoved = entry.ownMoved || IsMarked(moving_.bits, object)};
        // 딸린 것은 붙은 곳을 기억해야 하고, 순간이동은 횟수를 올려야 한다. 두 번 꺼낸 것은 앞의
        // 것을 쓴 뒤에 뒤의 것을 읽어야 한다.
        if (object.IsNull() || entry.teleported || entry.ownTeleported ||
            replication_.IsCompanion(object) || IsRepeated(object)) {
            continue;
        }

        handles[index] = entry.actor;
        transforms[index] = TransformOf(object);
        block.items[index].transform = transforms[index];
    }

    ObjectRegistry& objects = world_.Objects();
    const ObjectAccessContext access = world_.Access();
    block.isBorrowed =
        objects.ResolveMany(access, Span<const ObjectHandle>(handles, count), block.actors)
            .IsOk() &&
        objects.ResolveMany(access, Span<const ObjectHandle>(transforms, count), block.transforms)
            .IsOk();
    for (uint32 index = 0; block.isBorrowed && index < count; ++index) {
        const Actor* const actor = block.actors.At(index);
        roots[index] = actor != nullptr ? actor->RootComponent() : ObjectHandle{};
        block.items[index].root = roots[index];
    }

    // 하나라도 빌리지 못했으면 하나씩 읽어 하나씩 실패한다.
    block.isBorrowed =
        block.isBorrowed &&
        objects.ResolveMany(access, Span<const ObjectHandle>(roots, count), block.roots).IsOk();
}

void NetPlacementWriter::Read(Block& block, Span<const MovedActor> moved) noexcept {
    if (!block.isBorrowed) {
        return;
    }

    for (uint32 index = 0; index < moved.Size(); ++index) {
        const MovedActor& entry = moved[index];
        const Actor* const actor = block.actors.At(index);
        const SceneComponent* const root = block.roots.At(index);
        const NetTransform* const transform = block.transforms.At(index);
        // 앵커는 World의 표에 있다.
        if (actor == nullptr || root == nullptr || transform == nullptr || root->HasAnchor()) {
            continue;
        }

        // 루트는 자기 Actor의 component다(SetRootComponent). 그래서 두 작업이 한 cache를 쓰지
        // 않는다.
        ROCKS_ASSERT(root->GetOwner() == entry.actor);

        const NetPlacement current = transform->Placement();
        if (current.Follows() != actor->Replication().replicateTransform) {
            continue;
        }

        const bool isAttached = current.mode == NetPlacementMode::Attached;
        if (isAttached) {
            if (entry.isRelinked || root->Parent().IsNull()) {
                continue;
            }
        } else if (current.mode != NetPlacementMode::World || !root->Parent().IsNull() ||
                   root->PlacementTracking() != ActorTransformTracking::Own) {
            // 부모가 없으면 적을 이동은 자기 것뿐이다. 이미 그렇게 적고 있어야 Track이 할 일이
            // 없다.
            continue;
        }

        Planned& item = block.items[index];
        if (isAttached && !item.ownMoved) {
            item.path = Path::Carried;
            continue;
        }

        NetPlacement next = current;
        NetPlacementSource::SetTransform(next, isAttached ? root->AttachedTransform()
                                                          : root->WorldTransformOrComponents());
        if (NetPlacementSource::Repair(next, current)) {
            continue; // 오류를 알리는 것은 Write다
        }

        item.place.translation = next.location;
        item.place.rotation = next.rotation;
        item.place.scale = next.scale;
        item.absolute = NetPlacementSource::AbsoluteFlags(*root);
        item.path = isAttached ? Path::Attached : Path::Loose;
    }
}

bool NetPlacementWriter::WriteOne(const MovedActor& taken, const Block* block,
                                  uint32 index) noexcept {
    const NetObjectId object = replication_.Find(taken.actor);
    if (object.IsNull()) {
        return true;
    }

    // 속도가 있던 것은 부모만 움직였어도 멈춘 뒤의 0을 써야 한다. 쓰지 못한 것도 그렇게 되돌린다.
    // 되돌린 것은 World에 있으므로 이번 패스에 다시 쓰지 않는다. 다시 붙은 것일 수 있다.
    MovedActor moved = taken;
    moved.ownMoved = moved.ownMoved || IsMarked(moving_.bits, object);
    Mark(written_, object);

    // 게임이 재정의한 Velocity와 부모의 GetSocketTransform이 이 안에서 불린다. 거기서 뒤 차례의
    // 것을 옮기거나 떼거나 없앨 수 있다. 되돌려 적는 것은 이쪽이 한 일이라 견준 뒤에 한다.
    const Marks before = Now();
    Vec3d location;
    bool hasLocation = false;
    bool isMoving = false;
    Optional<Vec3d> velocity;
    bool isWritten = block != nullptr && WriteAtOnce(moved, object, *block, index, location,
                                                     hasLocation, isMoving, velocity);
    if (isWritten) {
        ++writtenAtOnce_;
    } else {
        isWritten = Write({.actor = moved.actor,
                           .object = object,
                           .transform = TransformOf(object),
                           .companion = replication_.IsCompanion(object),
                           .teleported = moved.teleported,
                           .ownMoved = moved.ownMoved,
                           .ownTeleported = moved.ownTeleported,
                           .velocity = velocity ? &*velocity : nullptr,
                           .moved = &moved},
                          isMoving)
                        .IsOk();
    }

    interest_.NoteMoved(moved, object, hasLocation ? &location : nullptr);
    const bool isSame = Now() == before;
    if (!isWritten) {
        world_.MarkActorMoved(moved);
    } else if (isMoving) {
        KeepMoving(moved.actor, object);
    }

    return isSame;
}

bool NetPlacementWriter::WriteAtOnce(const MovedActor& moved, NetObjectId object,
                                     const Block& block, uint32 index, Vec3d& location,
                                     bool& hasLocation, bool& isMoving,
                                     Optional<Vec3d>& known) noexcept {
    const Planned& item = block.items[index];
    if (item.path == Path::Steps || item.object != object ||
        TransformOf(object) != item.transform) {
        return false;
    }

    const Actor& actor = *block.actors.At(index);
    const SceneComponent& root = *block.roots.At(index);
    NetTransform& transform = *block.transforms.At(index);
    const NetPlacement current = transform.Placement();
    const bool isAttached = item.path != Path::Loose;
#if ROCKS_BUILD_DEBUG
    if (isAttached) {
        // 다시 정하라고 적는 곳이 빠지면 여기서 드러난다.
        ROCKS_ASSERT(source_.IsStillAttached(object, root, current));
        ROCKS_ASSERT(root.PlacementTracking() == (interest_.NeedsParentMoves(moved.actor, object)
                                                      ? ActorTransformTracking::WithParent
                                                      : ActorTransformTracking::Own));
    }
#endif
    if (item.path == Path::Carried) {
        return true; // 상대 값은 그대로다
    }

    // 게임이 재정의할 수 있다. 하나에 한 번만 부르므로 읽은 것은 Write도 쓴다.
    const Marks before = Now();
    known = actor.Velocity();
    if (Now() != before) {
        return false; // 빌린 주소도 옛것일 수 있다
    }

    if (replication_.Find(moved.actor) != object || TransformOf(object) != item.transform ||
        actor.RootComponent() != item.root) {
        return false;
    }

    // 용접된 동안의 속도는 부모의 것이라 받는 쪽도 부모에서 읽는다.
    const Vec3d velocity = isAttached && current.welded ? Vec3d() : *known;
    if (!velocity.IsFinite()) {
        return false; // 오류를 알리는 것은 Write다
    }

    NetPlacement next = current;
    if (!isAttached) {
        NetPlacementSource::Clear(next);
        next.mode = NetPlacementMode::World;
        location = root.WorldLocation();
        hasLocation = true;
    }

    next.absolute = item.absolute;
    NetPlacementSource::SetTransform(next, item.place);
    transform.SetPlacement(next);
    transform.SetVelocity(velocity);
    isMoving = velocity != Vec3d();
    return true;
}

} // namespace rocks::net
