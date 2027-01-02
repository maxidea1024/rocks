#pragma once

#include "WorldSaveTestSupport.h"

#include <Engine/Engine.h>
#include <SaveGameTestFixtures/SaveGameTestFixtures.module.generated.h>
#include <WorldSave/WorldSaveEngineSubsystem.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// World 상태를 저장 객체에 담고 다음 World에 되돌리는 시험의 장면이다(Docs/Design/SaveGame.ko.md
// 7.1절 SV-D31·D32).
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

namespace rocks::world_save_test {

inline const EngineSubsystemType RestoreOnly[] = {WorldSaveEngineSubsystem::Type()};

inline Result<void> RegisterRestoreTypes(ModuleRegistration& modules) noexcept {
    if (auto registered = generated::SaveGameTestFixtures::RegisterModuleTypes(modules);
        !registered) {
        return registered;
    }

    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

// 리플렉션 없이 상태만 담는 저장 객체다.
struct PlainSave final : SaveData {
    using SaveData::SaveData;
};

struct Receipt {
    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
};

inline WorldRestoreCallback OnRestored(Allocator& allocator, Receipt& receipt) noexcept {
    auto made =
        WorldRestoreCallback::TryCreate(allocator, [&receipt](Result<void> restored) noexcept {
            ++receipt.calls;
            receipt.error = restored ? ErrorCode::None : restored.Error();
        });
    return made ? Move(made.Value()) : WorldRestoreCallback();
}

// 맵에 상자 둘을 둔다.
inline bool AuthorCrates(World& world, ObjectHandle level) noexcept {
    return !SpawnCrate(world, level, FirstEntity).IsNull() &&
           !SpawnCrate(world, level, SecondEntity).IsNull();
}

// 실제 엔진에서 맵을 열고 닫는다. author가 맵을 채운다.
struct RestoreScene {
    using Author = bool (*)(World& world, ObjectHandle level) noexcept;

    explicit RestoreScene(uint64 context, Author author = &AuthorCrates) noexcept
        : authoring(context), body(authoring.allocator) {
        config.modules = &rocks::test::ProcessModules();
        config.subsystems = RestoreOnly;
        config.registerModuleTypes = &RegisterRestoreTypes;
        config.fixedFrameDeltaSeconds = FrameSeconds;
        auto made = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!made) {
            return;
        }

        engine = Move(made.Value());
        started = engine->Initialize(config).IsOk();
        ready = started && authoring.ready && authoring.Author(body, author);
    }

    ~RestoreScene() {
        Stop();
        engine.Reset();
    }

    void Stop() noexcept {
        if (started) {
            started = false;
            CHECK(engine->Shutdown());
        }
    }

    WorldSaveEngineSubsystem& Restores() noexcept {
        return *engine->GetSubsystem<WorldSaveEngineSubsystem>();
    }

    // authority가 거짓이면 클라이언트의 World다.
    World* MakeWorld(bool authority = true) noexcept {
        const WorldSubsystemType subsystems[] = {WorldSaveSubsystem::Type(),
                                                 WorldSaveSubsystem::ClientGuardType()};
        WorldCreateDesc desc;
        desc.name = "Arena";
        desc.hasAuthority = authority;
        desc.subsystems = subsystems;
        auto made = engine->CreateWorld(desc);
        return made ? made.Value() : nullptr;
    }

    static LevelAdoptOptions MapOptions(AssetId map) noexcept {
        LevelAdoptOptions options;
        options.main = true;
        options.levelAsset = map;
        return options;
    }

    // world에 맵을 주 레벨로 올린다.
    bool OpenMap(World& world, AssetId map = MapAsset) noexcept {
        auto prepared = PrepareBody(allocator, world, body, MapOptions(map));
        return prepared && AdoptPreparedLevel(world, Move(prepared.Value())).IsOk();
    }

    // 새 World에서 맵을 연다.
    World* Open(AssetId map = MapAsset) noexcept {
        World* world = MakeWorld();
        return world != nullptr && OpenMap(*world, map) ? world : nullptr;
    }

    bool Close(World* world) noexcept {
        return engine->DestroyWorld(world).IsOk() && engine->RunFrame().IsOk();
    }

    bool Restore(const SaveData& data) noexcept {
        Receipt receipt;
        return Restores().Restore(data, OnRestored(allocator, receipt)) && engine->RunFrame() &&
               receipt.calls == 1 && receipt.error == ErrorCode::None;
    }

    static WorldSaveSubsystem& Save(World& world) noexcept {
        return *world.GetSubsystem<WorldSaveSubsystem>();
    }

    static int32 Coins(World& world, const Guid& entity) noexcept {
        auto coins =
            world.With<WorldSaveCrate>(world.FindActorByEntityId(entity),
                                       [](WorldSaveCrate& crate) noexcept { return crate.coins; });
        return coins ? coins.Value() : -1;
    }

    static bool SetCoins(World& world, const Guid& entity, int32 coins) noexcept {
        return world
            .With<WorldSaveCrate>(world.FindActorByEntityId(entity),
                                  [coins](WorldSaveCrate& crate) noexcept { crate.coins = coins; })
            .IsOk();
    }

    SystemAllocator allocator;
    SaveScene authoring;
    LevelBodyEncodeResult body;
    EngineConfig config;
    UniquePtr<Engine> engine;
    bool started = false;
    bool ready = false;
};

} // namespace rocks::world_save_test
