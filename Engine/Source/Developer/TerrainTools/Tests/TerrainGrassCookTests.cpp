// 지형 component 행에 grass map을 싣는 쿠킹의 시험이다(Docs/Design/Terrain 6.8.2절 "쿠킹" TN11e1):
// 키가 맞는 map만 싣고, 없거나 낡은 map은 거부한다. grass를 내지 않는 머티리얼과 화면 없는 대상은
// map을 보지 않는다. 행의 너겟 키는 머티리얼이 쓰는 함수의 수정까지 따른다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "TerrainComponentCookTestSupport.h"
#include "TerrainGrassAssetsTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Terrain/Components/TerrainCookedComponentData.h>
#include <Terrain/Grass/TerrainGrassMapFormat.h>
#include <TerrainMaterial/TerrainMaterialModule.h>
#include <TerrainTools/Cook/TerrainComponentDataCooker.h>
#include <TerrainTools/Cook/TerrainGrassTypeCook.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_grass_cook_tests_file {

using namespace rocks::test::terrain_component_cook;
using namespace rocks::test::terrain_grass_assets;

namespace {

// grass를 내는 머티리얼을 쓰는 지형의 행 쿠킹 장면이다.
struct GrassCookScene {
    GrassCookScene(AssetEnv& env, Sources& sources) noexcept
        : cook(env, sources),
          grass(env, cook.assets.set, cook.assets.lock, cook.assets.hooks, cook.tokens) {
        ready = cook.ready && grass.ready && UseMaterial(GrassMaterialId);
        cook.context.registry = &cook.assets.set.Registry();
        cook.context.access = cook.assets.set.Access();
        cook.context.dependencies = &grass.opener;
        cook.context.index = &cook.assets.project.index;
    }

    bool UseMaterial(uint64 id) noexcept {
        return grass.UseMaterial(cook.data.GetWorld(), cook.data.owner, id);
    }

    bool StoreMap(SharedPtr<const TerrainGrassMap> map) noexcept {
        return grass.StoreMap(cook.data.GetWorld(), cook.data.components[0], Move(map));
    }

    bool StoreMeadow() noexcept {
        return grass.StoreMeadow(cook.data.GetWorld(), cook.data.components[0], DataQuads);
    }

    // component 0을 쿠킹한 결과다.
    ErrorCode Cook(Array<uint8>& out) noexcept {
        const LevelComponentCookInput input = cook.Input(0);
        auto cooked = cook.Cook(input, out);
        return cooked ? ErrorCode::None : cooked.Error();
    }

    // 쿠킹한 행에 실린 grass map의 byte 수다. 쿠킹하지 못하면 시험이 실패하고 0이다.
    usize CookedMapBytes() noexcept {
        Array<uint8> out(TerrainAllocator());
        CHECK(Cook(out) == ErrorCode::None);
        auto parsed = TerrainCookedComponentData::TryRead(out.View());
        CHECK(parsed);
        return parsed ? parsed.Value().grassMap.Size() : 0;
    }

    ContentHash Key() noexcept {
        auto key = cook.Key(cook.Input(0));
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    }

    CookScene cook;
    GrassAssets grass;
    bool ready = false;
};

bool GrassCookEnvironment(AssetEnv& env, Sources& sources) noexcept {
    return CookEnvironment(env, sources) && RegisterTerrainMaterialTypes(env.modules).IsOk();
}

} // namespace

// 지금 입력으로 만든 map은 그대로 실린다. 비었다고 계산한 map은 byte가 없다.
TEST(TerrainTools_GrassCookCarriesTheMap) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(GrassCookEnvironment(env, sources));
    GrassCookScene scene(env, sources);
    REQUIRE(scene.ready && scene.StoreMeadow());
    Array<uint8> out(TerrainAllocator());
    REQUIRE(scene.Cook(out) == ErrorCode::None);
    auto parsed = TerrainCookedComponentData::TryRead(out.View());
    REQUIRE(parsed);
    auto map = TerrainGrassMapFormat::TryUnpack(parsed.Value().grassMap.View());
    REQUIRE(map && map.Value());
    CHECK(map.Value()->ComponentSizeQuads() == DataQuads);
    REQUIRE(map.Value()->Planes().Size() == 1);
    CHECK(map.Value()->Planes()[0].name.View() == GrassOutputName);
    CHECK(map.Value()->Planes()[0].weights[0] == GrassOutputWeight);

    auto empty = TerrainGrassMap::TryCreateEmpty(DataQuads);
    REQUIRE(empty && scene.StoreMap(Move(empty.Value())));
    CHECK(scene.CookedMapBytes() == 0);
    CHECK(scene.cook.data.logs.ToolErrors() == 0);
    REQUIRE(scene.cook.data.GetWorld().Shutdown());
}

// map이 없거나, 칠한 값이나 머티리얼이 달라진 뒤의 map이면 레벨을 다시 저장하라고 알린다. 화면 없는
// 대상은 map을 보지 않는다.
TEST(TerrainTools_GrassCookRefusesOldMaps) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(GrassCookEnvironment(env, sources));
    GrassCookScene scene(env, sources);
    REQUIRE(scene.ready);
    Array<uint8> out(TerrainAllocator());
    CHECK(scene.Cook(out) == ErrorCode::NotReady && out.IsEmpty());
    CHECK(scene.cook.data.logs.ToolErrors() == 1);

    REQUIRE(scene.StoreMeadow());
    CHECK(scene.Cook(out) == ErrorCode::None);
    REQUIRE(scene.cook.data.GetWorld().With<TerrainComponent>(
        scene.cook.data.components[0], [](TerrainComponent& value) noexcept {
            value.EditData()->merged.weights[0].weights[3] ^= 1;
        }));
    CHECK(scene.Cook(out) == ErrorCode::NotReady && out.IsEmpty());

    REQUIRE(scene.StoreMeadow());
    CHECK(scene.Cook(out) == ErrorCode::None);
    REQUIRE(scene.grass.Touch<MaterialFunction>(GrassFunctionId));
    CHECK(scene.Cook(out) == ErrorCode::NotReady);

    scene.cook.profile.graphicsBackends.Clear();
    CHECK(scene.Cook(out) == ErrorCode::None && out.IsEmpty());
    REQUIRE(scene.cook.data.GetWorld().Shutdown());
}

// grass가 없는 머티리얼, 비운 머티리얼, 색인에 없거나 머티리얼이 아닌 에셋은 map 없이 쿠킹한다.
// 저장된 map이 있어도 싣지 않는다.
TEST(TerrainTools_GrassCookWithoutGrassOutput) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(GrassCookEnvironment(env, sources));
    GrassCookScene scene(env, sources);
    REQUIRE(scene.ready && scene.StoreMeadow());
    REQUIRE(scene.CookedMapBytes() != 0);
    constexpr uint64 MissingId = 5499;
    for (const uint64 material : {uint64{0}, MissingId, CookGrassId}) {
        REQUIRE(scene.UseMaterial(material));
        CHECK(scene.CookedMapBytes() == 0);
    }

    REQUIRE(scene.UseMaterial(GrassMaterialId));
    REQUIRE(
        scene.grass.Edit<Material>(GrassMaterialId, [](nodegraph::GraphDocument& graph) noexcept {
            graph.graphs[0].nodes.Clear();
            return true;
        }));
    CHECK(scene.CookedMapBytes() == 0);
    REQUIRE(scene.cook.data.GetWorld().Shutdown());
}

// 의존을 열 수 없는 쿠킹은 머티리얼이 있을 때만 거부한다. grass가 없다고 짐작하지 않는다.
TEST(TerrainTools_GrassCookNeedsDependencies) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(GrassCookEnvironment(env, sources));
    GrassCookScene scene(env, sources);
    REQUIRE(scene.ready && scene.StoreMeadow());
    scene.cook.context.dependencies = nullptr;
    Array<uint8> out(TerrainAllocator());
    CHECK(scene.Cook(out) == ErrorCode::NotReady && out.IsEmpty());
    REQUIRE(scene.UseMaterial(0));
    CHECK(scene.Cook(out) == ErrorCode::None);
    REQUIRE(scene.cook.data.GetWorld().Shutdown());
}

// 행의 너겟 키는 머티리얼을 바꾸거나, 머티리얼이나 그것이 부르는 함수를 고쳐 저장하면 바뀐다. 이미
// 쿠킹한 행을 다시 쓰면 낡은 map을 알리지 못한다. 상관없는 에셋을 저장하면 그대로다.
TEST(TerrainTools_GrassCookKeyFollowsFunctions) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(GrassCookEnvironment(env, sources));
    GrassCookScene scene(env, sources);
    REQUIRE(scene.ready);
    const ContentHash first = scene.Key();
    CHECK(scene.Key() == first);
    constexpr uint64 OtherFunctionId = 5595;
    REQUIRE(scene.grass.CreateGraph<MaterialFunction>("/Game/Terrain/OtherFunction",
                                                      OtherFunctionId, "MaterialFunction"));
    CHECK(scene.Key() == first);

    REQUIRE(scene.grass.Touch<MaterialFunction>(GrassFunctionId));
    const ContentHash second = scene.Key();
    CHECK(!(second == first));
    REQUIRE(scene.grass.Touch<Material>(GrassMaterialId));
    const ContentHash third = scene.Key();
    CHECK(!(third == second) && !(third == first));
    REQUIRE(scene.UseMaterial(0));
    CHECK(!(scene.Key() == third));
    REQUIRE(scene.cook.data.GetWorld().Shutdown());
}

// 이 레벨을 굽는 바깥 레벨의 키도 머티리얼이 부르는 함수의 수정을 따른다. 바깥 레벨의 쿠킹 키는
// 안쪽 레벨의 의존을 따르지 않기 때문이다. 지형이 없는 레벨은 쓰는 것이 없다.
TEST(TerrainTools_GrassCookEmbeddedKeyFollowsFunctions) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(GrassCookEnvironment(env, sources));
    GrassCookScene scene(env, sources);
    REQUIRE(scene.ready);
    AssetIndexEntry level(env.allocator);
    REQUIRE(level.dependencies.TryPushBack(PackageDependencyEntry{
        FixedId(GrassMaterialId), PackageDependencyKind::Hard, TypeId{}, false}));
    const TerrainComponentDataCooker cooker;
    const auto keyOf = [&]() noexcept {
        NuggetKeyWriter writer;
        CHECK(cooker.WriteEmbeddedLevelKey(writer, level, scene.cook.assets.project.index));
        auto key = writer.Finish();
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    };
    const ContentHash plain = keyOf();
    REQUIRE(scene.grass.Touch<MaterialFunction>(GrassFunctionId));
    CHECK(keyOf() == plain);

    constexpr usize TypeTextBytes = 36;
    char storage[TypeTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    REQUIRE(text.TryAppendFormat("{}", GeneratedType<TerrainComponent>::Id()));
    PackageTag tag(env.allocator);
    REQUIRE(tag.key.TryAssign(LevelBodyTypeTagKey) && tag.value.TryAssign(text.View()) &&
            level.tags.TryPushBack(Move(tag)));
    const ContentHash first = keyOf();
    CHECK(!(first == plain) && keyOf() == first);
    REQUIRE(scene.grass.Touch<MaterialFunction>(GrassFunctionId));
    CHECK(!(keyOf() == first));
    REQUIRE(scene.cook.data.GetWorld().Shutdown());
}

// 화면이 있는 대상은 grass 종류의 메시와 머티리얼을 따라가고, 전용 서버는 프로파일의 설정을 따른다.
TEST(TerrainTools_GrassTypeCookFollowsMeshes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    const TerrainGrassTypeCookProcessor processor;
    const AssetIndexEntry entry(env.allocator);
    TargetProfile client(env.allocator);
    REQUIRE(client.graphicsBackends.TryEmplaceBack(env.allocator) &&
            client.graphicsBackends[0].TryAssign("D3D12"));
    const TargetProfile server(env.allocator);
    const PackageDependencyEntry soft{FixedId(1), PackageDependencyKind::Soft, TypeId{}, false};
    const PackageDependencyEntry hard{FixedId(1), PackageDependencyKind::Hard, TypeId{}, false};
    CHECK(processor.ClassifyCookDependency(entry, client, soft) == CookDependencyRule::Follow);
    CHECK(processor.ClassifyCookDependency(entry, server, soft) == CookDependencyRule::Default);
    CHECK(processor.ClassifyCookDependency(entry, client, hard) == CookDependencyRule::Default);

    DefaultCookProcessor fallback;
    CookProcessorTable table(env.allocator, env.types, fallback);
    CHECK(RegisterTerrainGrassTypeCookProcessor(nullptr, table).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace rocks::test::terrain_grass_cook_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
