#pragma once

#include "SavedWorld.h"

#include <World/WorldSaveSource.h>

namespace rocks {

class ConstructionContext;

} // namespace rocks

namespace rocks::world_save {

// 게임이 만든 Actor 가운데 World와 함께 저장할 것(Actor::SavesWithWorld)을 담고 다시 만든다
// (Docs/Design/SaveGame.ko.md 7.1절 SV-D30). prefab은 인스턴스째 다룬다.
class SpawnedActorKeeper {
public:
    // saved는 이 객체보다 오래 산다.
    SpawnedActorKeeper(Allocator& allocator, SavedWorld& saved) noexcept
        : allocator_(allocator), saved_(saved), instances_(allocator), owners_(allocator),
          warned_(allocator), leaving_(allocator) {
    }

    // 파괴가 요청됐지만 아직 World에 있는 Actor를 적는다(World::CollectRequestedDestroys). 담을 때
    // 이미 지운 것으로 다룬다. 담기 전마다 부른다. 실패는 할당뿐이다.
    Result<void> SetLeaving(Span<const ObjectHandle> actors) noexcept;

    // SetLeaving이 적은 Actor다.
    const HashSet<ObjectHandle>& Leaving() const noexcept {
        return leaving_;
    }

    // 게임이 prefab을 만들었다. 어느 prefab의 인스턴스인지는 이때만 알 수 있다.
    void AddInstance(World& world, const SpawnedPrefabInstance& spawned) noexcept;

    // 지금 있는 것을 out 뒤에 담는다. 실패는 할당뿐이다.
    Result<void> CaptureLive(World& world, Array<SavedSpawn>& out) noexcept;

    // level이 내려간다. 그 안의 것을 saved에 담는다.
    void CaptureLevel(World& world, ObjectHandle level) noexcept;

    // level이 올라왔다. saved에 있던 그 레벨의 것을 다시 만들고 saved에서 뺀다. 만들지 못한 것은
    // Error 로그를 남기고 saved에 둔다.
    void Respawn(World& world, ObjectHandle level) noexcept;

    // saved에 남은 prefab을 상주시킨다. 상주가 아닌 것은 건너뛴다.
    void HoldPrefabs(World& world) noexcept;

    bool IsRespawning() const noexcept {
        return current_ != nullptr;
    }

    // 다시 만드는 중인 것에 entity가 있으면 저장된 값을 쓴다. 실패는 transaction을 이어 갈 수 없을
    // 때뿐이다.
    Result<void> Apply(ConstructionContext& transaction, const StagedSavedActor& staged) noexcept;

    // 레벨이 주지 않은 Actor가 World에 들어왔다.
    SavedActorArrival Arrive(const Guid& entity) const noexcept;

    // 다시 만드는 중인 것 가운데 entity에 되돌린 값이다. 없으면 null이다.
    const SavedActor* Restoring(const Guid& entity) const noexcept;

private:
    struct Instance {
        explicit Instance(Allocator& allocator) noexcept : actors(allocator) {
        }

        AssetId prefab;
        Transform transform;
        bool overridden = false;
        // Play 전에 맵 코드가 만들어 담지 않는다.
        bool byMapCode = false;
        // override를 저장하지 않는다는 경고를 이미 남겼다.
        bool warned = false;
        // 처음 만들었을 때의 Actor 모두다. 지금 없는 것은 게임이 지웠다.
        Array<Guid> actors;
    };

    Result<void> CaptureFrom(World& world, ObjectHandle level, Array<SavedSpawn>& out) noexcept;
    // 저장 표시를 켰지만 맵 코드가 Play 전에 만들어 담지 않는 Actor를 한 번 알린다. 실패는
    // 할당뿐이다.
    Result<void> ReportMapActors(World& world, ObjectHandle level) noexcept;
    Result<void> CaptureSingle(World& world, ObjectHandle actor, const Guid& entity,
                               const SavedLevelKey& level, Array<SavedSpawn>& out) noexcept;
    Result<void> CaptureInstance(World& world, const Guid& id, Instance& instance,
                                 const SavedLevelKey& level, Array<SavedSpawn>& out) noexcept;
    Result<void> RecordInstance(World& world, const SpawnedPrefabInstance& spawned) noexcept;
    // 만들지 못한 spawn의 자식이 이미 쓴 기록을 다음에 다시 쓰게 한다.
    void KeepChildren(const SavedSpawn& spawn) noexcept;
    // 참이면 spawn을 더 두지 않는다. 거짓이면 다음에 다시 시도한다.
    bool SpawnAgain(World& world, ObjectHandle level, SavedSpawn& spawn) noexcept;
    Result<void> SpawnActorAgain(World& world, ObjectHandle level, SavedSpawn& spawn) noexcept;
    Result<void> SpawnPrefabAgain(World& world, ObjectHandle level, SavedSpawn& spawn) noexcept;
    void ForgetDeadInstances(World& world) noexcept;
    bool IsAlive(World& world, ObjectHandle actor) const noexcept;
    // 맵 코드가 만든 Actor는 저장하지 않는다고 한 번 알린다.
    void WarnMapActor(const Guid& entity) noexcept;
    // entity에 대한 첫 경고인지다.
    bool WarnOnce(const Guid& entity) noexcept;

    Allocator& allocator_;
    SavedWorld& saved_;
    // 인스턴스 Guid가 열쇠다.
    HashMap<Guid, Instance> instances_;
    // Entity ID에서 인스턴스 Guid로 간다.
    HashMap<Guid, Guid> owners_;
    HashSet<Guid> warned_;
    // 파괴가 요청된 Actor다.
    HashSet<ObjectHandle> leaving_;
    // instances_가 이만큼 차면 사라진 인스턴스를 솎는다.
    usize pruneAt_ = 64;
    // 지금 다시 만드는 것이다. hook 안에서 다른 레벨이 올라오면 겹칠 수 있다.
    SavedSpawn* current_ = nullptr;
};

} // namespace rocks::world_save
