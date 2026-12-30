#pragma once

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <World/Tests/CountingLightScene.h>
#include <World/World.h>

#if ROCKS_WITH_EDITOR_DATA
namespace component_edit_test_support {

// World 하나와 편집할 컴포넌트 하나다.
//
// 사용 예:
//   ComponentEditRig rig;
//   REQUIRE(rig.ready && rig.Add<PointLightComponent>() && rig.Frame());
struct ComponentEditRig : ComponentEditTarget {
    explicit ComponentEditRig(WorldKind kind = WorldKind::Editor) noexcept
        : ownedTypes(ownedAllocator), modules(ownedTypes, ownedAllocator) {
        WorldDesc desc;
        desc.name = "ComponentEdit";
        desc.context = {0x434f4d5045444954ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        ready = RegisterWorldTypes(modules).IsOk();
        auto created = UniquePtr<World>::TryMake(ownedAllocator, ownedAllocator, ownedTypes, desc);
        if (!ready || !created) {
            ready = false;
            return;
        }

        ownedWorld = Move(created.Value());
        world = ownedWorld.Get();
        types = &ownedTypes;
        allocator = &ownedAllocator;
        ready = world->Initialize().IsOk() && world->SetRenderLightScene(&scene).IsOk();
    }

    ~ComponentEditRig() {
        if (ownedWorld) {
            CHECK(ownedWorld->Shutdown().IsOk());
        }

        ownedWorld.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Add() noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return false;
        }

        auto added = world->AddComponent<T>(actor.Value());
        component = added ? added.Value() : ObjectHandle{};
        type = GeneratedType<T>::Id();
        return !component.IsNull();
    }

    // 렌더 항목을 만들거나 없앤다(편집 frame 하나).
    bool Frame() noexcept {
        return world->UpdateEditorFrame(0.0).IsOk();
    }

    SystemAllocator ownedAllocator;
    TypeRegistry ownedTypes;
    ModuleRegistration modules;
    CountingLightScene scene;
    UniquePtr<World> ownedWorld;
    bool ready = false;
};

} // namespace component_edit_test_support
#endif
