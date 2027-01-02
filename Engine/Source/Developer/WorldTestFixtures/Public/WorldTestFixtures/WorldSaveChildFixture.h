#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/ChildActorComponent.h>
#include <WorldTestFixtures/WorldSaveFixture.h>

// 자식 Actor의 저장을 보는 시험 대상이다(Docs/Design/EngineRuntime 47.14절).
namespace rocks::world_fixture {

// 자식을 둘 자리와 전지를 선언한 Actor다. 파생 클래스는 이름과 값이 모두 같고 클래스만 다르다.
ROCKS_CLASS()
class WorldSaveMounted : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    // OnAwake가 부른다. 시험이 hook 안에서 일을 벌일 때 쓰고, 끝나면 null로 돌려놓는다.
    using AwakeHook = Result<void> (*)(WorldSaveMounted& actor, void* user) noexcept;
    ROCKS_WORLDTESTFIXTURES_API static void SetAwakeHook(AwakeHook hook, void* user) noexcept;

    ROCKS_WORLDTESTFIXTURES_API Result<void> OnAwake() noexcept override;

    ObjectHandle Mount() const noexcept {
        return mount.Handle();
    }

    ObjectHandle Battery() const noexcept {
        return battery.Handle();
    }

    ROCKS_PROPERTY(Edit, SaveGame) int32 coins = 0;
    // OnAwake가 본 coins다.
    ROCKS_PROPERTY(Transient) int32 coinsAtAwake = -1;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<ChildActorComponent> mount;
    ROCKS_PROPERTY(Subobject) ObjectRef<WorldSaveBattery> battery;
};

ROCKS_CLASS()
class WorldSaveTank final : public WorldSaveMounted {
    ROCKS_GENERATED_BODY()

public:
    using WorldSaveMounted::WorldSaveMounted;
};

ROCKS_CLASS()
class WorldSaveGun final : public WorldSaveMounted {
    ROCKS_GENERATED_BODY()

public:
    using WorldSaveMounted::WorldSaveMounted;
};

ROCKS_CLASS()
class WorldSaveOtherGun final : public WorldSaveMounted {
    ROCKS_GENERATED_BODY()

public:
    using WorldSaveMounted::WorldSaveMounted;
};

ROCKS_CLASS()
class WorldSaveSight final : public WorldSaveMounted {
    ROCKS_GENERATED_BODY()

public:
    using WorldSaveMounted::WorldSaveMounted;
};

} // namespace rocks::world_fixture
