#include "LevelScriptTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <ReflectionTestFixtures/InstancedStructFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::level_script_test {

bool RegisterLevelScriptSceneTypes(ModuleRegistration& modules) noexcept {
    return RegisterGameplayTypes(modules).IsOk() &&
           generated::ReflectionTestFixtures::RegisterModuleTypes(modules).IsOk();
}

RootRef<Object> MakeUnreadableObject(TypeRegistry& types, World& world,
                                     ObjectHandle outer) noexcept {
    using reflection_fixture::InstancedDepth16;
    using reflection_fixture::InstancedHolder;
    ObjectAccessScope scope(world.Access());
    ObjectRegistry& objects = world.Objects();
    auto made = objects.NewObject<Object>(world.Access(), GeneratedType<InstancedHolder>::Id(),
                                          outer, "Unreadable");
    if (!made) {
        return {};
    }

    auto resolved = objects.Resolve<InstancedHolder>(world.Access(), made.Value().Handle());
    if (!resolved) {
        return {};
    }

    auto holder = resolved.Value().Get();
    // struct의 멤버에 담은 깊이 16 struct는 경로가 상한보다 한 단계 길다.
    if (!holder ||
        !holder.Value()->host.value.Emplace<InstancedDepth16>(types, objects.ObjectAllocator())) {
        return {};
    }

    return Move(made.Value());
}

} // namespace rocks::level_script_test

#endif // ROCKS_WITH_EDITOR_DATA
