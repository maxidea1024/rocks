#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Hlod/HlodActor.generated.h>
#include <Hlod/HlodActor.h>
#include <Hlod/HlodModule.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// HlodActor의 기본값 시험이다(Docs/Design/Hlod 2.5절).
using namespace rocks;
namespace hlod_actor_tests_file {

TEST(HlodActor_DefaultsAreStatic) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWorldTypes(modules));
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
        REQUIRE(world.Value()->Shutdown());
    }

    REQUIRE(modules.Unregister());
}

} // namespace hlod_actor_tests_file
