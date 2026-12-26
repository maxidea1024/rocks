#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>
#include <World/SoftEntityId.h>

// World 상태 저장 시험 대상이다(Docs/Design/SaveGame.ko.md 7절 — WorldSave 모듈).
namespace rocks {

class SubobjectDefaultsContext;

} // namespace rocks

namespace rocks::world_fixture {

// 표시 없는 멤버를 가진 저장 struct다. 필드에 표시가 있으면 멤버 표시와 관계없이 통째로 저장한다.
ROCKS_STRUCT()
struct WorldSaveStats {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 kills = 0;
    ROCKS_PROPERTY() int32 deaths = 0;
};

// 저장 필드가 있는 Actor다.
ROCKS_CLASS()
class WorldSaveCrate final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit WorldSaveCrate(Allocator& allocator) noexcept
        : Actor(allocator), note(allocator), target(allocator) {
    }

    ROCKS_WORLDTESTFIXTURES_API Result<void> OnAwake() noexcept override;

    ROCKS_PROPERTY(SaveGame) int32 coins = 0;
    ROCKS_PROPERTY(SaveGame) String note;
    ROCKS_PROPERTY(SaveGame) WorldSaveStats stats;
    ROCKS_PROPERTY(SaveGame) SoftEntityId target;
    // null로 저장된다.
    ROCKS_PROPERTY(SaveGame) WeakObjectRef<Object> nearby;
    // 저장하지 않는 필드다. 늘 레벨이 준 값으로 돌아온다.
    ROCKS_PROPERTY() int32 plain = 0;
    // OnAwake가 본 coins와 깨어난 횟수다.
    ROCKS_PROPERTY(Transient) int32 coinsAtAwake = -1;
    ROCKS_PROPERTY(Transient) int32 awakeCount = 0;
};

// 저장 필드가 있는 Component다.
ROCKS_CLASS()
class WorldSaveBattery final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    using SceneComponent::SceneComponent;

    ROCKS_PROPERTY(SaveGame) int32 charge = 0;
    // OnRegister가 본 charge다.
    ROCKS_PROPERTY(Transient) int32 chargeAtRegister = -1;

protected:
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnRegister() noexcept override;
};

// 저장할 값을 그때그때 정하는 Component다(SV-D39). 값의 주인은 live고, reading은 담는 동안만
// 채운다.
ROCKS_CLASS()
class WorldSaveMeter final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    using SceneComponent::SceneComponent;

    // reading과 serial을 저장할지다.
    ROCKS_PROPERTY() bool savesReading = false;
    ROCKS_PROPERTY() bool savesSerial = false;
    ROCKS_PROPERTY(Notify, SaveGame) int32 reading = 0;
    ROCKS_PROPERTY(Notify, SaveGame) int32 serial = 0;
    ROCKS_PROPERTY(Transient) int32 live = 0;
    // OnRegister가 본 값이다.
    ROCKS_PROPERTY(Transient) int32 readingAtRegister = -1;
    ROCKS_PROPERTY(Transient) int32 serialAtRegister = -1;
    // 켜면 OnSavingWorldState가 실패한다.
    ROCKS_PROPERTY(Transient) bool failsToSave = false;
    ROCKS_PROPERTY(Transient) int32 savingCalls = 0;
    ROCKS_PROPERTY(Transient) int32 savedCalls = 0;

protected:
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnRegister() noexcept override;
    ROCKS_WORLDTESTFIXTURES_API bool SavesField(const Guid& field) const noexcept override;
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnSavingWorldState() noexcept override;
    ROCKS_WORLDTESTFIXTURES_API void OnWorldStateSaved() noexcept override;
};

// 게임이 만드는, WorldSaveMeter를 루트로 선언한 Actor다.
ROCKS_CLASS()
class WorldSaveMeterBox final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<WorldSaveMeter> meter;
};

// 저장할 수 없는 강한 참조에 저장 표시를 단 Actor다.
ROCKS_CLASS()
class WorldSaveLinkActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    ROCKS_PROPERTY(SaveGame) int32 count = 0;
    ROCKS_PROPERTY(SaveGame) ObjectRef<Actor> link;
};

// 버전이 오른 클래스다. Migrate가 v1의 옛 coins 필드 ID를 지금 ID로 옮긴다.
ROCKS_CLASS(Version = 2)
class WorldSaveVersionedActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    // v1 Record에서 coins를 담던 필드 ID다.
    static constexpr Guid LegacyCoinsFieldId{0x5753434f494e53ull, 1};

    ROCKS_WORLDTESTFIXTURES_API static Result<Array<uint8>>
    Migrate(Allocator& allocator, TypeId type, uint32 from, uint32 to,
            Span<const uint8> source) noexcept;

    ROCKS_PROPERTY(SaveGame) int32 coins = 0;
    // 저장 표시가 없는 필드다. 저장 Record에 있어도 쓰지 않는다.
    ROCKS_PROPERTY() int32 plain = 0;
};

// 버전이 올랐지만 Migrate가 없는 클래스다.
ROCKS_CLASS(Version = 2)
class WorldSaveStaleActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    ROCKS_PROPERTY(SaveGame) int32 coins = 0;
};

// 게임이 만드는 물건이다. 기본 자리가 원점이 아닌 전지를 루트로 선언한다.
ROCKS_CLASS()
class WorldSaveDrop final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    // 루트의 기본 상대 위치(x, cm)와 충전량이다.
    static constexpr double DefaultRootX = 10.0;
    static constexpr int32 DefaultCharge = 40;

    // OnAwake가 부른다. 시험이 hook 안에서 일을 벌일 때 쓰고, 끝나면 null로 돌려놓는다.
    using AwakeHook = Result<void> (*)(WorldSaveDrop& drop, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API static void SetAwakeHook(AwakeHook hook, void* user) noexcept;

    ROCKS_WORLDTESTFIXTURES_API static Result<void>
    InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnAwake() noexcept override;

    ROCKS_PROPERTY(SaveGame) int32 coins = 0;
    // OnAwake가 본 coins다.
    ROCKS_PROPERTY(Transient) int32 coinsAtAwake = -1;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<WorldSaveBattery> battery;
};

} // namespace rocks::world_fixture
