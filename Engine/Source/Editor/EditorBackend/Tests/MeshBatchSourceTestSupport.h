#pragma once

#include "EditorLevelSessionTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorBackend/AssetEditing/AssetWriteScope.h>
#include <Prefab/PrefabModule.h>
#include <PrefabEditor/EditorLevelWorld.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 레벨 메시 묶기의 원본 레벨을 고치는 시험 도구다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md
// 16.43.9절, Docs/Design/RocksStrata 58.6절). 묶음 Actor 시험과 묶기 메뉴 시험이 같이 쓴다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::mesh_batch_source_test {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor_level_session_test::LevelScene;

// 색인에 없는 메시다. 묶기는 값만 본다.
inline constexpr uint64 ChairMesh = 5761;
inline constexpr uint64 TableMesh = 5762;
inline constexpr ContextId SourceContext{0x4d42414354ull, 1};
inline constexpr double PlaceStep = 100.0;

inline Transform Place(int32 index) noexcept {
    return Transform(Quatd::Identity(), Vec3d(PlaceStep * double(index), 0.0, 0.0), Vec3d::One());
}

inline bool RegisterBatchTypes(ModuleRegistration& modules) noexcept {
    return RegisterPrefabTypes(modules).IsOk() && RegisterWorldIntegrationTypes(modules).IsOk();
}

// level을 임시 World에 열어 fn(EditorLevelWorld&, Level handle)으로 고치고 저장한다. 편집 세션의
// 패키지 집합을 쓴다. 편집 세션이 연 레벨에는 쓰지 않는다.
template <class Fn>
bool EditSavedLevel(LevelScene& scene, AssetEnv& env, uint64 level, Fn&& fn) noexcept {
    EditorPackageSet& packages = scene.base.session.Packages();
    EditorLevelWorldDesc desc;
    desc.packages = &packages;
    desc.types = &env.types;
    desc.names = &env.names;
    desc.name = "MeshBatchSource";
    desc.context = SourceContext;
    EditorLevelWorld world(env.allocator);
    if (!world.Open(desc)) {
        return false;
    }

    // fn이 놓은 prefab도 저장한다.
    auto sync = PrefabPlacementSync::Create(env.allocator, world.Placements());
    if (!sync) {
        return false;
    }

    auto opened = world.OpenLevel(FixedId(level), true, nullptr);
    if (!opened || !fn(world, opened.Value().level) || !world.Get().Settle()) {
        return false;
    }

    auto scope = scene.base.session.BeginWrite();
    return scope && SaveLevel(env.allocator, packages, scope.Value().Lock(), world.Get(),
                              opened.Value().level, FixedId(level))
                        .IsOk();
}

// level에 정적 메시 Actor를 meshes의 순서로 줄지어 더한다.
inline bool AddMeshesToLevel(LevelScene& scene, AssetEnv& env, uint64 level,
                             std::initializer_list<uint64> meshes) noexcept {
    return EditSavedLevel(scene, env, level, [&](EditorLevelWorld& opened, ObjectHandle handle) {
        World& world = opened.Get();
        int32 index = 0;
        for (const uint64 mesh : meshes) {
            auto made = world.SpawnActor<StaticMeshActor>(SpawnParams::At(Place(index++), handle));
            SoftObjectRef<StaticMesh> reference(env.allocator);
            if (!made || !reference.TryAssign(FixedId(mesh), StringView())) {
                return false;
            }

            ObjectHandle root;
            (void)world.With<Actor>(made.Value(),
                                    [&](Actor& value) noexcept { root = value.RootComponent(); });
            if (!world.With<StaticMeshComponent>(root, [&](StaticMeshComponent& value) noexcept {
                    return value.SetStaticMesh(reference);
                })) {
                return false;
            }
        }

        return true;
    });
}

} // namespace rocks::mesh_batch_source_test

#endif
