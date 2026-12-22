#pragma once

#include <Core/Memory/UniquePtr.h>
#include <World/World.h>
#include <World/WorldSaveSource.h>

namespace rocks {

// 레벨이 준 Actor의 바뀐 상태를 World 안에 담아 두고 되돌린다(Docs/Design/SaveGame.ko.md 7절). UE
// 대응은 LevelStreamingPersistence 플러그인의 ULevelStreamingPersistenceManager다.
//
// 스트리밍 셀이나 레벨 인스턴스가 내려가면 그 레벨의 상태를 담고, 다시 올라오면 되돌린다. 게임이
// 부를 함수는 없다. 담는 것은 셋이다.
//   - 값: 저장 표시(ROCKS_PROPERTY(SaveGame), Sparks의 @save)가 있는 필드 가운데 레벨이 준 값과
//     달라진 것. OnRegister·OnAwake보다 먼저 되돌리므로 hook이 저장된 값을 본다.
//   - 위치: 저장 필드가 있는 Movable Actor의 루트(부모가 없을 때).
//   - 파괴: 게임이 파괴한 Actor. 다시 올라올 때 깨어나지 않고 사라진다. 저장 필드가 없어도 된다.
// 게임 중에 만든 Actor와 붙인 Component는 아직 담지 않는다.
//
// 사용 예(모듈 catalog를 쓰지 않는 호스트가 World 목록에 직접 넣을 때):
//   config.worldSubsystems.TryPushBack(WorldSaveSubsystem::Type());
//
// Game·Tryout World에만 만든다. 스레드: World의 게임 스레드에서만 쓴다.
class ROCKS_WORLDSAVE_API WorldSaveSubsystem final : public WorldSubsystem, public WorldSaveSource {
public:
    explicit WorldSaveSubsystem(Allocator& allocator) noexcept;
    ~WorldSaveSubsystem() override;

    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    // entity(World 안 Entity ID)의 Actor를 게임이 파괴했는지다.
    bool IsActorRemoved(const Guid& entity) const noexcept;
    // 값이나 위치를 담아 둔 Actor 수다. 지금 World에 있는 Actor의 새 값은 레벨이 내려갈 때 담는다.
    usize SavedActorCount() const noexcept;

    bool HasSavedValues() const noexcept override;
    Result<void> ApplySavedValues(ConstructionContext& transaction,
                                  Span<const StagedSavedActor> actors) noexcept override;
    SavedActorArrival OnActorArriving(World& world, ObjectHandle actor,
                                      const Guid& entity) noexcept override;
    void OnActorDestroyed(World& world, ObjectHandle actor, const Guid& entity) noexcept override;

private:
    struct State;

    static void OnLevelChange(void* owner, World& world, ObjectHandle level,
                              LevelChange change) noexcept;

    Allocator& allocator_;
    UniquePtr<State> state_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::WorldSaveSubsystem, ROCKS_WORLDSAVE_API)
