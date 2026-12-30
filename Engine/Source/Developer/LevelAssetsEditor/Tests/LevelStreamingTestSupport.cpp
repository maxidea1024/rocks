#include "LevelStreamingTestSupport.h"

#include <ObjectSerialization/ObjectGraph.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldTypes.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::level_streaming_test {

bool RegisterFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
}

bool AdoptMovedMain(DescriptorScene& scene, const Transform& levelTransform) noexcept {
    constexpr Guid MovedInstance{0x4d4f5645ull, 1};
    World& editor = *scene.world;
    if (!editor.DestroyLevel(scene.level) || !editor.Settle()) {
        return false;
    }

    auto source = editor.CreateLevel("Source");
    if (!source) {
        return false;
    }

    auto bytes =
        SaveObjectGraph(scene.env.allocator, editor.Objects(), editor.Access(), source.Value());
    auto permit = editor.BeginExternalCreation();
    if (!bytes || !permit) {
        return false;
    }

    ObjectGraphLoadOptions options;
    options.worldOnlyCreationKey = permit.Value().CreationKey();
    auto loaded = LoadObjectGraph(scene.env.allocator, editor.Objects(), scene.env.types,
                                  editor.Access(), bytes.Value().View(), options);
    if (!loaded) {
        return false;
    }

    scene.level = loaded.Value().Handle();
    LevelAdoptOptions adopt;
    adopt.levelInstanceGuid = MovedInstance;
    adopt.levelAsset = FixedId(MainId);
    adopt.levelTransform = levelTransform;
    const bool adopted = editor.AdoptLevel(Move(loaded.Value()), Move(adopt)).IsOk();
    permit.Value().Release();
    return adopted;
}

} // namespace rocks::level_streaming_test
