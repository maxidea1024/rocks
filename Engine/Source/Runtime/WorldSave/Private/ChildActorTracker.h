#pragma once

#include "SavedWorld.h"
#include "TrackedObjects.h"

#include <Core/Containers/HashSet.h>
#include <World/WorldSaveSource.h>

namespace rocks {

class ConstructionContext;
class World;

} // namespace rocks

namespace rocks::world_save {

// 지금 World에 있는 자식 Actor의 처음 값을 쥐고 달라진 것만 SavedWorld::children에 담는다
// (Docs/Design/EngineRuntime 47.14절). 처음 값은 클래스의 기본값에 템플릿을 쓴 값이다.
//
// 기록은 한 번만 쓴다. 게임이 자식을 없애고 다시 만들면 템플릿의 값에서 시작한다.
class ChildActorTracker {
public:
    // saved는 이 객체보다 오래 산다.
    ChildActorTracker(Allocator& allocator, SavedWorld& saved) noexcept
        : allocator_(allocator), saved_(saved), live_(allocator) {
    }

    // 공개 전 child에 쓸 기록이 있으면 쓴다. 실패는 transaction을 이어 갈 수 없을 때뿐이다.
    Result<void> Apply(ConstructionContext& transaction, const SavedChildActor& child) noexcept;

    // 막 들어온 child의 처음 값을 적고, 쓴 기록이 있으면 표시한다.
    void Track(World& world, const SavedChildActor& child) noexcept;

    // child가 없어진다. 만들지 못해 되돌리는 것이면(failed) 기록을 다음에 다시 쓴다.
    void End(const Guid& entity, bool failed) noexcept;

    // level이 내려간다. 그 자식들의 상태를 담고 잊는다. leaving은 파괴를 요청했지만 아직 World에
    // 있는 Actor다.
    void CaptureLevel(World& world, ObjectHandle level,
                      const HashSet<ObjectHandle>& leaving) noexcept;

    // 지금 있는 자식 모두의 상태를 담는다. 실패는 할당뿐이고, 그때까지 담은 것은 남는다.
    Result<void> CaptureAll(World& world, const HashSet<ObjectHandle>& leaving) noexcept;

    // 게임이 만든 가장 바깥 부모가 World에도 저장에도 없는 기록을 버린다. leavingLevel의 부모는
    // 없는 것으로 친다. 되살리는 중에는(SpawnedActorKeeper::IsRespawning) 부르지 않는다. 그때
    // 만드는 것은 저장에서 빠져 있다. 실패는 할당뿐이고, 그러면 아무것도 버리지 않는다.
    Result<void> DropRootless(World& world, ObjectHandle leavingLevel,
                              const HashSet<ObjectHandle>& leaving) noexcept;

private:
    struct TrackedChild {
        explicit TrackedChild(Allocator& allocator) noexcept : objects(allocator) {
        }

        ObjectHandle level;
        Guid parent;
        Guid root;
        bool rootFromLevel = false;
        TypeId type;
        Array<TrackedObject> objects;
    };

    // child에 쓸 수 있는 기록이다. 없으면 null이다.
    SavedChild* FindWaiting(const SavedChildActor& child) noexcept;
    Result<void> TrackValues(World& world, const SavedChildActor& child,
                             const SavedChild* restored) noexcept;
    // 지금 상태와 맞지 않는 기록을 버린다. 담기 전에 한 번 부른다.
    Result<void> DropStale(World& world, const HashSet<ObjectHandle>& leaving) noexcept;
    Result<void> Capture(World& world, const Guid& entity, TrackedChild& child,
                         const HashSet<ObjectHandle>& leaving) noexcept;
    // child나 그 위의 부모에 아직 쓰지 않은 기록이 있는지다. 맞는 자식이 곧 올 수 있다.
    bool HasWaitingAbove(World& world, ObjectHandle child) const noexcept;

    Allocator& allocator_;
    SavedWorld& saved_;
    // 자식의 Entity ID가 열쇠다.
    HashMap<Guid, TrackedChild> live_;
};

} // namespace rocks::world_save
