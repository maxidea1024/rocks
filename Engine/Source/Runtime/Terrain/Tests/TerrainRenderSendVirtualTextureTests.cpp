// 지형 component가 보내는 런타임 가상 텍스처 값, weightmap과 구멍 자리, 텍스처 스트리밍 거리 배율의
// 시험이다(Docs/Design/VirtualTexture 8.1절과 8.3절, Docs/Design/Renderer 37.5s절, Terrain 2.5절).
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Object/SoftObjectRef.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/TerrainEngineAssetIds.h>

#include "TerrainRenderSendTestSupport.h"

namespace rocks::test::terrain_render_send_virtual_texture_tests_file {

using namespace rocks::test::terrain_render_send;

namespace {

constexpr AssetId VirtualGround{Guid{0x73656e6476740000ull, 1}};
constexpr AssetId VirtualSnow{Guid{0x73656e6476740000ull, 2}};
constexpr AssetId VirtualGrass{Guid{0x73656e6476740000ull, 3}};
constexpr IntVec2 VirtualBase{0, 0};

// component 하나를 그린 상태다.
struct VirtualScene {
    VirtualScene() noexcept : components(TerrainAllocator()) {
        SendMust(rig.Ready());
        rig.scene.Connect();
        const IntVec2 bases[] = {VirtualBase};
        terrain = rig.Spawn({}, bases, components);
        heightmap = SendHeightmap(1);
    }

    // weightmaps는 null일 수 있다.
    void Draw(const SharedPtr<const TerrainWeightmaps>& weightmaps) noexcept {
        TerrainRenderDataAssignment slots[1];
        slots[0].component = components[0];
        slots[0].slot = SendSlot(heightmap, 0);
        slots[0].weightmaps = weightmaps;
        SendMust(rig.GetWorld().With<TerrainProxy>(terrain, [&](TerrainProxy& proxy) noexcept {
            return proxy.SetRenderData(Span<TerrainRenderDataAssignment>(slots));
        }));
        SendMust(rig.Tick());
    }

    // proxy의 값을 바꾸고 다시 보낸다.
    template <class Function>
    void Change(Function&& function) noexcept {
        SendMust(rig.GetWorld().With<TerrainProxy>(terrain, [&](TerrainProxy& proxy) noexcept {
            function(proxy);
            return proxy.ResendRenderValues();
        }));
        SendMust(rig.Tick());
    }

    const SendFakeScene::Item& Sent() const noexcept {
        const SendFakeScene::Item* item = rig.scene.Find(VirtualBase);
        SendMust(item != nullptr);
        return *item;
    }

    SendRig rig;
    Array<ObjectHandle> components;
    ObjectHandle terrain{};
    SharedPtr<TerrainRenderTexture> heightmap;
};

void AddVirtualTexture(TerrainProxy& proxy, AssetId asset, const char* objectPath = "") noexcept {
    SoftObjectRef<Object> reference(proxy.virtualTextures.GetAllocator());
    reference.asset = asset;
    SendMust(reference.objectPath.TryAssign(StringView(objectPath)));
    SendMust(proxy.virtualTextures.TryPushBack(Move(reference)));
}

// 텍스처 두 장에 grass와 구멍을 하나씩 두는 묶음이다. hole이 거짓이면 구멍 대신 다른 layer다.
SharedPtr<const TerrainWeightmaps> VirtualWeightmaps(TerrainTestWorld& fixture,
                                                     bool hole) noexcept {
    Array<TerrainWeightmapAllocation> allocations(TerrainAllocator());
    const AssetId layers[] = {VirtualGrass, hole ? EngineTerrainHoleLayerId : VirtualSnow};
    const char* names[] = {"Grass", "Other"};
    const int32 channels[] = {0, 2};
    for (usize index = 0; index < 2; ++index) {
        TerrainWeightmapAllocation allocation(TerrainAllocator());
        allocation.layerInfo.asset = layers[index];
        allocation.layerName = fixture.Intern(names[index]);
        allocation.textureIndex = static_cast<int32>(index);
        allocation.channel = channels[index];
        SendMust(allocations.TryPushBack(Move(allocation)));
    }

    Array<SharedPtr<TerrainRenderTexture>> textures(TerrainAllocator());
    SendMust(textures.TryPushBack(SendHeightmap(1)));
    SendMust(textures.TryPushBack(SendHeightmap(1)));
    auto made = TerrainWeightmaps::Create(allocations.View(), Move(textures));
    SendMust(made);
    return Move(made.Value());
}

} // namespace

// 기본값은 가상 텍스처에 그리지 않는 지형이다.
TEST(Terrain_RenderSendVirtualTextureDefaults) {
    VirtualScene scene;
    scene.Draw({});
    const SendFakeScene::Item& item = scene.Sent();
    CHECK(item.virtualTextureCount == 0 && item.weightmapCount == 0);
    CHECK(item.desc.holeWeightmap.IsNull());
    CHECK(item.desc.virtualTextureHeight == render::RenderTerrainVirtualTextureHeight::Mesh);
    CHECK(item.desc.virtualTextureNumLods == 6 && item.desc.virtualTexture.lodBias == 0);
    CHECK(item.desc.virtualTexture.mainPass == render::RenderVirtualTextureMainPass::Always);
    REQUIRE(scene.rig.GetWorld().Shutdown());
}

// 주인 proxy의 목록과 값을 보낸다. 비었거나 되풀이된 항목과 에셋 안의 객체를 가리키는 항목은 뺀다.
TEST(Terrain_RenderSendVirtualTextureValues) {
    VirtualScene scene;
    scene.Draw({});
    scene.Change([](TerrainProxy& proxy) noexcept {
        AddVirtualTexture(proxy, VirtualGround);
        AddVirtualTexture(proxy, AssetId{});
        AddVirtualTexture(proxy, VirtualGround);
        AddVirtualTexture(proxy, VirtualGrass, "Inner");
        AddVirtualTexture(proxy, VirtualSnow);
        proxy.virtualTextureNumLods = 3;
        proxy.virtualTextureLodBias = 2;
        proxy.virtualTextureMainPass = VirtualTextureMainPass::FromVirtualTexture;
    });
    const SendFakeScene::Item& item = scene.Sent();
    REQUIRE(item.virtualTextureCount == 2);
    CHECK(item.virtualTextures[0].asset == VirtualGround &&
          item.virtualTextures[1].asset == VirtualSnow);
    CHECK(item.desc.virtualTextureNumLods == 3 && item.desc.virtualTexture.lodBias == 2);
    CHECK(item.desc.virtualTexture.mainPass ==
          render::RenderVirtualTextureMainPass::FromVirtualTexture);
    CHECK(!item.desc.virtualTexture.castHiddenShadow);

    // 픽셀에서 읽는 높이의 두 가지다.
    scene.Change([](TerrainProxy& proxy) noexcept { proxy.virtualTextureRenderWithQuad = true; });
    CHECK(scene.Sent().desc.virtualTextureHeight ==
          render::RenderTerrainVirtualTextureHeight::PixelTriangle);
    scene.Change([](TerrainProxy& proxy) noexcept { proxy.virtualTextureQuadHighQuality = false; });
    CHECK(scene.Sent().desc.virtualTextureHeight ==
          render::RenderTerrainVirtualTextureHeight::PixelBilinear);

    // 손으로 고친 파일의 값은 범위로 자른다.
    scene.Change([](TerrainProxy& proxy) noexcept {
        proxy.virtualTextureNumLods = 300;
        proxy.virtualTextureLodBias = -5;
    });
    CHECK(scene.Sent().desc.virtualTextureNumLods == render::TerrainMaxVirtualTextureLods);
    CHECK(scene.Sent().desc.virtualTexture.lodBias == 0);
    CHECK(scene.rig.logs.Errors() == 0);
    REQUIRE(scene.rig.GetWorld().Shutdown());
}

// 주인 proxy의 스트리밍 거리 배율을 보낸다. 손으로 고친 파일의 음수는 0, 유한하지 않은 값은 1이다.
TEST(Terrain_RenderSendStreamingMultiplier) {
    VirtualScene scene;
    scene.Draw({});
    CHECK(scene.Sent().desc.streamingDistanceMultiplier == 1.0f);
    scene.Change([](TerrainProxy& proxy) noexcept { proxy.streamingDistanceMultiplier = 2.5f; });
    CHECK(scene.Sent().desc.streamingDistanceMultiplier == 2.5f);
    scene.Change([](TerrainProxy& proxy) noexcept { proxy.streamingDistanceMultiplier = -3.0f; });
    CHECK(scene.Sent().desc.streamingDistanceMultiplier == 0.0f);
    scene.Change([](TerrainProxy& proxy) noexcept {
        proxy.streamingDistanceMultiplier = platform::PlatformMath::Infinity<float>();
    });
    CHECK(scene.Sent().desc.streamingDistanceMultiplier == 1.0f);
    CHECK(scene.rig.logs.Errors() == 0);
    REQUIRE(scene.rig.GetWorld().Shutdown());
}

// weightmap은 모두 보내고, 엔진의 구멍 layer가 있는 텍스처와 채널을 따로 적는다.
TEST(Terrain_RenderSendHoleWeightmap) {
    VirtualScene scene;
    const SharedPtr<const TerrainWeightmaps> holes = VirtualWeightmaps(scene.rig.fixture, true);
    scene.Draw(holes);
    REQUIRE(scene.Sent().weightmapCount == 2);
    for (usize index = 0; index < 2; ++index) {
        const SlotHandle texture = holes->textures[index]->RenderTexture();
        CHECK(!texture.IsNull() && scene.Sent().weightmaps[index].slot == texture);
    }

    CHECK(scene.Sent().desc.holeWeightmap.slot == holes->textures[1]->RenderTexture());
    CHECK(scene.Sent().desc.holeChannel == 2);

    // 구멍 layer가 없는 묶음으로 바꾸면 구멍도 없다.
    const SharedPtr<const TerrainWeightmaps> plain = VirtualWeightmaps(scene.rig.fixture, false);
    scene.Draw(plain);
    CHECK(scene.Sent().weightmapCount == 2 && scene.Sent().desc.holeWeightmap.IsNull());
    CHECK(scene.Sent().weightmaps[1].slot == plain->textures[1]->RenderTexture());
    CHECK(scene.rig.scene.unknownHandles == 0 && scene.rig.logs.Errors() == 0);
    REQUIRE(scene.rig.GetWorld().Shutdown());
}

} // namespace rocks::test::terrain_render_send_virtual_texture_tests_file
