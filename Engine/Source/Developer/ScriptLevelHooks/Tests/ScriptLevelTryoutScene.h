#pragma once

#include "ScriptLevelPackageScene.h"

#include <LevelAssets/LevelAssetsModule.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Sparks 레벨 Tryout 시험들의 공용 장면이다: 편집과 다른 TypeRegistry, Sparks host에 묶인 World.
namespace rocks::test::script_level_tryout {

using script_level_package::FindScripts;
using script_level_package::SceneTimeStep;

// Tryout Engine의 타입 Registry를 흉내 낸다(편집기와 다른 Registry, 같은 모듈 집합).
struct TryoutTypes {
    TryoutTypes() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     RegisterScriptWorldTypes(modules).IsOk() &&
                     RegisterLevelAssetsTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
    }

    ~TryoutTypes() {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
};

// host에 묶인 World 하나다(소멸: Shutdown → EndWorld → World). host는 이 객체보다 오래 산다.
struct BoundWorld {
    BoundWorld(Allocator& allocator, TypeRegistry& types, ScriptProgramHost& scripts,
               WorldKind kind, uint64 salt) noexcept
        : host(scripts) {
        subsystems[0] = ScriptWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = kind == WorldKind::Tryout ? "SparksTryout" : "SparksEdit";
        desc.kind = kind;
        desc.context = {0x53505452ull, salt};
        desc.timeStep = SceneTimeStep;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        desc.outerSubsystems = {&FindScripts, &host};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made && made.Value()->Initialize()) {
            world = Move(made.Value());
        }

        ready = world && host.Session().BoundWorld() == world.Get();
    }

    ~BoundWorld() {
        if (!world) {
            return;
        }

        CHECK(world->Shutdown().IsOk());
        if (host.Session().BoundWorld() == world.Get()) {
            CHECK(host.Session().EndWorld(*world, ScriptWorldEnd::Travel).IsOk());
        }

        world.Reset();
    }

    BoundWorld(const BoundWorld&) = delete;
    BoundWorld& operator=(const BoundWorld&) = delete;

    ScriptProgramHost& host;
    WorldSubsystemType subsystems[1];
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace rocks::test::script_level_tryout
