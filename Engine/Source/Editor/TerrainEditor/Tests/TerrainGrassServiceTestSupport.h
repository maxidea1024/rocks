#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/AssetEditing/AssetWriteScope.h>
#include <TerrainMaterial/TerrainMaterialModule.h>

#include "../../../Developer/TerrainTools/Tests/TerrainGrassAssetsTestSupport.h"
#include "TerrainEditorServiceTestSupport.h"
#include "TerrainGrassBuildTestSupport.h"

// grass를 내는 머티리얼 에셋과 편집 World 서비스를 함께 둔 장면이다(Docs/Design/Terrain 6.8.7절 4).
// 서비스, 메뉴, 명령의 시험이 함께 쓴다.
namespace rocks::test::terrain_editor::grass_service_support {

using namespace service_support;
using grass_build_support::CurrentKey;
using grass_build_support::FakeGrassRenderer;
using grass_build_support::ReadGrass;
using terrain_grass_assets::GrassAssets;
using terrain_grass_assets::GrassFunctionId;
using terrain_grass_assets::GrassMaterialId;
using terrain_grass_assets::GrassOutputName;
using terrain_grass_assets::GrassTypeId;

inline bool RegisterGrassTypes(ModuleRegistration& modules) noexcept {
    return ServiceRegisterTerrainTypes(modules) && RegisterTerrainMaterialTypes(modules).IsOk();
}

// 레벨과 grass를 내는 머티리얼을 가진 장면이다. 에셋을 고치도록 쓰기 구간을 쥐고 있다.
struct GrassServiceScene {
    explicit GrassServiceScene(AssetEnv& env) noexcept : setup(env) {
        setup.level.extraTypes = &RegisterGrassTypes;
        if (!setup.Start(env, false) || !setup.Register() || !setup.OpenLevel()) {
            return;
        }

        auto begun = setup.level.base.session.BeginWrite();
        if (!begun) {
            return;
        }

        auto made = UniquePtr<editor::AssetWriteScope>::TryMake(allocator, Move(begun.Value()));
        if (!made) {
            return;
        }

        scope = Move(made.Value());
        auto created = UniquePtr<GrassAssets>::TryMake(
            allocator, env, setup.Packages(), scope->Lock(), setup.level.base.hooks, tokens);
        if (created) {
            assets = Move(created.Value());
            ready = assets->ready;
        }
    }

    SystemAllocator allocator;
    ServiceTerrainScene setup;
    Array<AssetTypeHookRegistration> tokens{allocator};
    UniquePtr<editor::AssetWriteScope> scope;
    UniquePtr<GrassAssets> assets;
    bool ready = false;
};

} // namespace rocks::test::terrain_editor::grass_service_support

#endif // ROCKS_WITH_EDITOR_DATA
