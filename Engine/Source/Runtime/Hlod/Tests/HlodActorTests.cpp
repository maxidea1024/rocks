#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Hlod/HlodActor.generated.h>
#include <Hlod/HlodActor.h>
#include <Hlod/HlodInstancedStaticMeshComponent.generated.h>
#include <Hlod/HlodInstancedStaticMeshComponent.h>
#include <Hlod/HlodModule.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// HlodActor와 인스턴스 컴포넌트의 시험이다(Docs/Design/Hlod 2.5절).
using namespace rocks;
namespace hlod_actor_tests_file {

TEST(HlodActor_DefaultsAreStatic) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWorldTypes(modules));
    REQUIRE(RegisterWorldIntegrationTypes(modules));
    REQUIRE(RegisterHlodTypes(modules));
    {
        WorldDesc desc;
        desc.name = "HlodActor";
        desc.context = {0x484c4f44ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto world = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        REQUIRE(world);
        REQUIRE(world.Value()->Initialize());
        auto actor = world.Value()->SpawnActor<HlodActor>();
        REQUIRE(actor);
        ObjectHandle root{};
        auto read = world.Value()->With<HlodActor>(actor.Value(), [&](HlodActor& value) noexcept {
            root = value.RootComponent();
            return value.stage == 0;
        });
        CHECK(read && read.Value());
        auto isStatic =
            world.Value()->With<SceneComponent>(root, [](SceneComponent& value) noexcept {
                return value.Mobility() == ComponentMobility::Static;
            });
        CHECK(isStatic && isStatic.Value());
        // 인스턴스 컴포넌트를 붙일 수 있고, 인스턴스 컴포넌트를 찾는 코드가 이것도 본다.
        auto added =
            world.Value()->AddComponentDeferred<HlodInstancedStaticMeshComponent>(actor.Value());
        REQUIRE(added);
        auto asBase = world.Value()->With<InstancedStaticMeshComponent>(
            added.Value(), [](InstancedStaticMeshComponent& value) noexcept {
                return value.PerInstanceSmData().Size() == 0;
            });
        CHECK(asBase && asBase.Value());
        REQUIRE(world.Value()->Shutdown());
    }

    REQUIRE(modules.Unregister());
}

} // namespace hlod_actor_tests_file
