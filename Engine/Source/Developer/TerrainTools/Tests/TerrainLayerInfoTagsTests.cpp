// layer info의 이름 태그 시험이다(Docs/Design/Terrain 8.10.4절): 저장한 이름이 색인 태그가 되고,
// 이름을 바꿔 저장하면 따르고, 이름이 없으면 태그도 없다. 같은 테이블에 두 번 등록하지 못한다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <Core/Error.h>
#include <Core/Text/String.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/TerrainModule.h>
#include <TerrainTools/World/TerrainLayerInfoTags.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_layer_info_tags_tests_file {

using namespace rocks::editor_set_test;

namespace {

constexpr uint64 LayerTagsId = 5490;
constexpr StringView LayerTagsPath = "/Game/Terrain/Grass_LayerInfo";

struct LayerTagsScene {
    LayerTagsScene(AssetEnv& env, Sources& sources) noexcept
        : scene(env, sources), tokens(env.allocator) {
        auto path = ParseLogicalPath(env.allocator, LayerTagsPath);
        ready = scene.ready && RegisterTerrainLayerInfoTags(scene.hooks, tokens).IsOk() && path &&
                scene.set.Create(path.Value(), GeneratedType<TerrainLayerInfo>::Id(),
                                 FixedId(LayerTagsId));
    }

    // 이름을 바꿔 저장한다.
    bool Save(Name name) noexcept {
        const ObjectHandle asset = RepresentativeOf(scene.set, LayerTagsId);
        return !asset.IsNull() &&
               asset_test::WithBorrow<TerrainLayerInfo>(scene.set.Registry(), asset,
                                                        [name](TerrainLayerInfo& value) noexcept {
                                                            value.layerName = name;
                                                            return true;
                                                        }) &&
               scene.set.Save(FixedId(LayerTagsId), scene.lock, EditorSaveOptions{});
    }

    // 색인에 있는 이름 태그의 값이다. 태그가 없으면 비어 있다.
    StringView Tag() noexcept {
        auto entry = scene.project.index.FindById(FixedId(LayerTagsId));
        CHECK(entry);
        if (entry) {
            for (const PackageTag& tag : entry.Value()->tags) {
                if (tag.key.View() == TerrainLayerInfoNameTag) {
                    return tag.value.View();
                }
            }
        }

        return {};
    }

    SaveScene scene;
    Array<AssetTypeHookRegistration> tokens;
    bool ready = false;
};

} // namespace

TEST(TerrainLayerInfoTags_FollowSavedName) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(env.Ready() && RegisterPhysicsAssetsTypes(env.modules) &&
            RegisterTerrainTypes(env.modules) && MakeSources(env, sources));
    LayerTagsScene scene(env, sources);
    REQUIRE(scene.ready);
    CHECK(RegisterTerrainLayerInfoTags(scene.scene.hooks, scene.tokens).Error() ==
          ErrorCode::AlreadyExists);

    // 이름이 없는 layer info는 태그를 내지 않는다.
    REQUIRE(scene.Save(Name{}));
    CHECK(scene.Tag().IsEmpty());

    auto grass = env.names.TryIntern("Grass");
    auto meadow = env.names.TryIntern("Meadow");
    REQUIRE(grass && meadow);
    REQUIRE(scene.Save(grass.Value()));
    CHECK(scene.Tag() == "Grass");
    REQUIRE(scene.Save(meadow.Value()));
    CHECK(scene.Tag() == "Meadow");
}

} // namespace rocks::test::terrain_layer_info_tags_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
