#include "TryoutSessionTestSupport.h"

#include <Base/Compiler.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

#if ROCKS_WITH_EDITOR_DATA
namespace rocks::tryout_session_test {

Result<void> RegisterSessionFixtures(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

EditScene::EditScene(asset_test::AssetEnv& env) noexcept : body(env.allocator) {
    if (!RegisterWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules) ||
        !RegisterSessionFixtures(env.modules)) {
        return;
    }

    WorldDesc desc;
    desc.name = "TryoutSessionEdit";
    desc.kind = WorldKind::Editor;
    desc.context = EditSceneContext;
    desc.timeStep = {SessionFrameSeconds, SessionMaxFrameSeconds, SessionMaxSubsteps};
    auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
    if (!made || !made.Value()->Initialize()) {
        return;
    }

    edit = Move(made.Value());
    auto level = edit->CreateLevel("SessionMain");
    if (!level) {
        return;
    }

    SpawnParams params;
    params.level = level.Value();
    for (uint32 index = 0; index < SessionActors; ++index) {
        auto actor = edit->SpawnActorDeferred<world_fixture::SaveActor>(params);
        if (!actor || !edit->AddComponent<world_fixture::SaveComponent>(actor.Value()) ||
            !edit->FinishSpawning(actor.Value())) {
            return;
        }
    }

    auto marker = edit->SpawnActorDeferred<world_fixture::EditorMarkerActor>(params);
    ready = marker && edit->FinishSpawning(marker.Value()) && SyncLevelsForTryout(*edit) &&
            EncodeLevelForTryout(env.allocator, *edit, level.Value(), nullptr, body);
}

} // namespace rocks::tryout_session_test
#endif
