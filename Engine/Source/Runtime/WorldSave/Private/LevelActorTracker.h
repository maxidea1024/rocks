#pragma once

#include "SavedFieldCapture.h"
#include "SavedWorld.h"

#include <World/WorldSaveSource.h>

namespace rocks::world_save {

// 지금 World에 있는, 레벨이 준 Actor의 기준값을 쥐고 달라진 것만 SavedWorld에 담는다
// (Docs/Design/SaveGame.ko.md 7.1절 SV-D25).
class LevelActorTracker {
public:
    // saved는 이 객체보다 오래 산다.
    LevelActorTracker(Allocator& allocator, SavedWorld& saved) noexcept
        : allocator_(allocator), saved_(saved), live_(allocator), levels_(allocator) {
    }

    // 막 올라온 actor의 기준을 적고, 저장된 위치가 있으면 arrival에 쓴다. 객체 하나를 담지 못해도
    // 나머지는 담고 그 오류를 돌려준다.
    Result<void> Track(World& world, ObjectHandle actor, const Guid& entity,
                       SavedActorArrival& arrival) noexcept;

    // 게임이 파괴한 Actor를 잊는다.
    void Forget(const Guid& entity) noexcept {
        live_.Erase(entity);
    }

    // level이 내려간다. 그 Actor의 상태를 담고 잊는다.
    void CaptureLevel(World& world, ObjectHandle level) noexcept;

    // 지금 있는 Actor 모두의 상태를 담는다. 실패는 할당뿐이고, 그때까지 담은 것은 남는다.
    Result<void> CaptureAll(World& world) noexcept;

private:
    // 저장 필드가 있는 객체 하나의 기준이다. handle 대신 이름 경로로 다시 찾는다(스크립트를 다시
    // 읽으면 객체가 새로 만들어진다).
    struct TrackedObject {
        explicit TrackedObject(Allocator& allocator) noexcept
            : path(allocator), baseline(allocator) {
        }

        String path;
        TypeId type;
        Array<SavedFieldHash> baseline;
        // 마지막으로 물었을 때 저장할 필드가 있었는지다(SV-D39).
        bool isUsed = false;
    };

    // 저장 필드가 있는 레벨 Actor 하나다.
    struct TrackedActor {
        explicit TrackedActor(Allocator& allocator) noexcept : objects(allocator) {
        }

        ObjectHandle level;
        Array<TrackedObject> objects;
        // 레벨이 준 루트 위치다. 부모가 있거나 움직일 수 없는 루트는 재지 않는다.
        bool hasRoot = false;
        Transform root;
        // 되돌린 위치다. 레벨이 준 위치를 모르므로 늘 다시 담는다.
        bool rootRestored = false;
        // 붙거나 떨어진 루트의 경고를 이미 남겼다.
        bool rootWarned = false;
    };

    Result<void> TrackObject(World& world, ObjectHandle actor, ObjectHandle object,
                             const Guid& entity, const SavedActor* restored,
                             TrackedActor& out) noexcept;
    Result<void> CaptureActor(World& world, const Guid& entity, TrackedActor& actor) noexcept;
    Result<SavedFieldCapture> CaptureObject(World& world, ObjectHandle actor, const Guid& entity,
                                            TrackedObject& tracked, SavedActor& out) noexcept;
    Result<void> KeepObject(const SavedActor& from, StringView path, TypeId type,
                            SavedActor& out) noexcept;
    // before는 앞서 담은 상태다(없으면 null).
    void CaptureRoot(World& world, ObjectHandle handle, const Guid& entity,
                     const SavedActor* before, TrackedActor& actor, SavedActor& out) noexcept;

    Allocator& allocator_;
    SavedWorld& saved_;
    // 저장 필드가 있는 레벨 Actor다. Entity ID가 열쇠다.
    HashMap<Guid, TrackedActor> live_;
    // 레벨마다 live_에 넣은 Actor다. 먼저 파괴된 Actor도 남아 있을 수 있다.
    HashMap<ObjectHandle, Array<Guid>> levels_;
};

} // namespace rocks::world_save
