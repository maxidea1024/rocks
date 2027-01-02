#pragma once

#include <Core/Memory/UniquePtr.h>
#include <SaveGame/SaveData.h>
#include <World/World.h>
#include <World/WorldSaveSource.h>

namespace rocks {

// 레벨에 놓인 Actor와 게임이 만든 Actor의 바뀐 상태를 World 안에 담아 두고
// 되돌린다(Docs/Design/SaveGame.ko.md 7절). UE 대응은 LevelStreamingPersistence 플러그인의
// ULevelStreamingPersistenceManager다.
//
// 스트리밍 셀이나 레벨 인스턴스가 내려가면 그 레벨의 상태를 담고, 다시 올라오면 되돌린다. 이 일은
// 게임이 부르지 않아도 늘 한다. 저장 파일에 남기려면 Capture로 저장 객체에 담고, 되돌릴 때는
// WorldSaveEngineSubsystem::Restore로 맡긴 뒤 맵을 연다. 담는 것은 넷이다.
//   - 값: 저장 표시(ROCKS_PROPERTY(SaveGame), Sparks의 @save)가 있는 필드 가운데 레벨이 준 값과
//     달라진 것. OnRegister·OnAwake보다 먼저 되돌리므로 hook이 저장된 값을 본다.
//   - 위치: 저장 필드가 있는 Movable Actor의 루트(부모가 없을 때).
//   - 파괴: 게임이 파괴한 Actor. 다시 올라올 때 깨어나지 않고 사라진다. 저장 필드가 없어도 된다.
//   - 생성: 게임이 만든 Actor 가운데 Actor::SavesWithWorld가 참인 것. 같은 Entity ID로 다시 만든다.
// ChildActorComponent가 만든 Actor는 부모가 다시 만들고, 저장 표시가 있는 필드 가운데 템플릿의 값과
// 달라진 것이 돌아온다(Docs/Design/EngineRuntime 47.14절).
// 담지 않는 것: 게임이 붙이거나 뗀 Component, 부착, 소유자, prefab을 만들 때 준 override.
//
// 사용 예(저장):
//   auto* worldSave = world.GetSubsystem<WorldSaveSubsystem>();
//   auto captured = world.With<HeroSave>(hero, [&](HeroSave& data) noexcept {
//       return worldSave->Capture(world, data);
//   });
//   if (captured) { (void)saves->Save(world.Objects(), hero, SaveSlot{"Main"}); }
//
// 사용 예(모듈 catalog를 쓰지 않는 호스트가 World 목록에 직접 넣을 때):
//   config.worldSubsystems.TryPushBack(WorldSaveSubsystem::Type());
//
// 권한이 있는(World::HasAuthority) Game·Tryout World에만 만든다. 클라이언트에는 없다. 상태는 서버가
// 보낸다. 스레드: World의 게임 스레드에서만 쓴다.
class ROCKS_WORLDSAVE_API WorldSaveSubsystem final : public WorldSubsystem, public WorldSaveSource {
public:
    explicit WorldSaveSubsystem(Allocator& allocator) noexcept;
    ~WorldSaveSubsystem() override;

    static WorldSubsystemType Type() noexcept;
    // 클라이언트 World를 열 때, 맡겨 둔 WorldSaveEngineSubsystem::Restore를 버리는 Subsystem이다.
    // 목록을 직접 만드는 호스트는 Type()과 함께 넣는다.
    static WorldSubsystemType ClientGuardType() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    // 지금 World의 상태를 data에 담는다. 이 맵의 것만 바꾸고 다른 맵의 상태는 그대로 둔다. 내려가
    // 있는 레벨의 상태도 담긴다. World가 끝나기 시작하면 담을 수 없으므로 맵을 옮기거나 게임을
    // 끝내기 전에 부른다. 오류: 주 레벨이 에셋이 아니면 Unsupported, World가 EndPlay를 시작했으면
    // ShuttingDown, 할당 실패. 실패하면 data는 그대로다.
    Result<void> Capture(World& world, SaveData& data) noexcept;

    // entity(World 안 Entity ID)의 Actor를 게임이 파괴했는지다.
    bool IsActorRemoved(const Guid& entity) const noexcept;
    // 값이나 위치를 담아 둔 Actor 수다. 지금 World에 있는 Actor의 새 값은 레벨이 내려갈 때 담는다.
    usize SavedActorCount() const noexcept;

    // 내려간 레벨에 있던, 게임이 만들었던 Actor와 prefab 인스턴스의 수다.
    usize SavedSpawnCount() const noexcept;

    // 값을 담아 둔 자식 Actor의 수다(ChildActorComponent). 지금 World에 있는 자식의 새 값은 레벨이
    // 내려가거나 Capture할 때 담는다.
    usize SavedChildCount() const noexcept;

    Result<void> OnMainLevelPreparing(World& world, AssetId level) noexcept override;
    bool HasSavedValues() const noexcept override;
    bool IsRespawning() const noexcept override;
    Result<void> ApplySavedValues(ConstructionContext& transaction,
                                  Span<const StagedSavedActor> actors) noexcept override;
    SavedActorArrival OnActorArriving(World& world, ObjectHandle actor,
                                      const Guid& entity) noexcept override;
    void OnLevelReady(World& world, ObjectHandle level) noexcept override;
    void OnPrefabSpawned(World& world, const SpawnedPrefabInstance& spawned) noexcept override;
    void OnActorDestroyed(World& world, ObjectHandle actor, const Guid& entity,
                          bool onClients) noexcept override;
    Result<void> ApplySavedChildValues(ConstructionContext& transaction,
                                       const SavedChildActor& child) noexcept override;
    void OnChildActorArriving(World& world, const SavedChildActor& child) noexcept override;
    void OnChildActorEnded(const Guid& entity, bool failed) noexcept override;

private:
    struct State;

    static void OnLevelChange(void* owner, World& world, ObjectHandle level,
                              LevelChange change) noexcept;

    Allocator& allocator_;
    UniquePtr<State> state_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::WorldSaveSubsystem, ROCKS_WORLDSAVE_API)
