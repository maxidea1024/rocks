#include "RuntimeMaterialTestSupport.h"
#include "TextureUseTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Material/EngineMaterialIds.h>
#include <RenderData/RenderTerrainDesc.h>
#include <TestSupport/Test.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Terrain/RenderTerrainScene.h>

// 지형 component가 텍스처를 쓰는 크기를 적는 규칙의 시험이다(Docs/Design/TextureStreaming 5.10.6절
// TS3f1): 칸의 길이로 재는 UV 0, 재지 않는 채널, 값 교체, 머티리얼을 기다리는 동안과 실패,
// 머티리얼의 새 판, 지우기와 연결 해제, 기록 실패, 머티리얼을 바꿀 때 새 텍스처를 기다리기, 가상
// 텍스처의 페이지에 그리는 크기와 다시 그리기.
namespace rocks::test {

namespace render_scene_terrain_texture_use_tests_file {

using namespace rocks::test::texture_use_test_support;
using rocks::test::runtime_material_test_support::FirstTexture;
using rocks::test::runtime_material_test_support::ParentAsset;
using rocks::test::runtime_material_test_support::ParentMaterial;
using rocks::test::runtime_material_test_support::SecondTexture;

constexpr AssetId GrassMaterial{Guid{0x5254545500000000ull, 1}};
constexpr AssetId RockMaterial{Guid{0x5254545500000000ull, 2}};
constexpr AssetId GrassTexture{Guid{0x5254545500000000ull, 3}};
constexpr AssetId RockTexture{Guid{0x5254545500000000ull, 4}};
constexpr AssetId TerrainDefaultTexture{Guid{0x5254545500000000ull, 5}};
// 새 텍스처를 기다리는 프레임 수다(RenderSceneTextureUses.cpp의 MaxTextureWaitFrames).
constexpr uint32 TerrainWaitFrames = 120;
constexpr AssetId TerrainGround{Guid{0x5254545500000000ull, 6}};
// 칸이 100 cm인 지형을 200 m 볼륨의 256 × 256 타일에 그리는 크기다.
constexpr double TerrainPageSize = 100.0 / (20000.0 / 65536.0);

struct TerrainUseRig : TextureUseRig {
    bool Open() noexcept {
        SetMaterial(GrassMaterial, grassTextures, MaterialRenderState::Ready);
        SetMaterial(RockMaterial, rockTextures, MaterialRenderState::Ready);
        SetMaterial(EngineDefaultSurfaceMaterialId, defaultTextures, MaterialRenderState::Ready);
        if (!Begin()) {
            return false;
        }

        terrain = world->GetRenderTerrainScene();
        const uint8 pixels[4 * 4 * 4] = {};
        auto added = terrain->AddTexture(render::TerrainTextureDesc{4, 4, 1}, pixels);
        heightmap = added ? added.Value() : SlotHandle{};
        return !heightmap.IsNull();
    }

    void SetMaterial(AssetId material, Span<const AssetId> textures,
                     MaterialRenderState state) noexcept {
        FakeResources::Entry& entry = resources.Ensure(material);
        entry.state = state;
        entry.textures = textures;
    }

    // 칸의 world 길이가 가로 quad.x, 세로 quad.y cm이고 x에 놓인 component다.
    render::TerrainRenderDesc Values(const Vec2d& quad, double x = 0.0) const noexcept {
        static constexpr uint8 Lods[2] = {0, 0};
        render::TerrainRenderDesc desc;
        desc.componentSizeQuads = 3;
        desc.subsectionSizeQuads = 3;
        desc.localToWorld.At(0, 0) = quad.x;
        desc.localToWorld.At(1, 1) = quad.y;
        desc.localToWorld.At(3, 0) = x;
        desc.bounds.origin = Vec3d(x, 0.0, 0.0);
        desc.bounds.boxExtent = Vec3d(150.0, 150.0, 10.0);
        desc.bounds.sphereRadius = 220.0;
        desc.heightmap = render::RenderTextureRef{heightmap};
        desc.lodToMaterial = Lods;
        desc.lastLodIndex = 1;
        desc.virtualTexture.textures =
            Span<const render::RenderVirtualTextureId>(ground, paints ? 1 : 0);
        return desc;
    }

    bool Add(const Vec2d& quad, Span<const SceneMaterialRef> materials) noexcept {
        auto added = terrain->AddComponent(ObjectHandle{}, Values(quad), materials);
        component = added ? added.Value() : SlotHandle{};
        return !component.IsNull();
    }

    bool Update(const render::TerrainRenderDesc& desc,
                Span<const SceneMaterialRef> materials) noexcept {
        return terrain->UpdateComponent(component, desc, materials).IsOk();
    }

    // 한 프레임을 보내고 실린 지형의 추가와 값 교체를 센다.
    bool Step(bool accepted = true) noexcept {
        RenderSceneFrame frame;
        if (!Frame(frame)) {
            return false;
        }

        const render::SceneChangeList& changes = frame.packets[0].changes;
        adds = changes.terrainAdds.Size();
        updates = changes.terrainUpdates.Size();
        redrawsOnly = updates != 0 && changes.terrainUpdates[0].onlyVirtualTextureEdit;
        edit = updates != 0 ? changes.terrainUpdates[0].desc.virtualTextureEdit
                            : render::RenderTerrainVirtualTextureEdit{};
        pendingLoads = changes.pendingLoads;
        connection->Commit(accepted);
        return Settle();
    }

    // 잔디로 그린 뒤 새 텍스처가 올라오지 않게 하고 바위로 바꾼다.
    bool ReplaceUnsettled() noexcept {
        if (!Open() || !Add(Vec2d(100.0, 100.0), grass) || !Step() || adds != 1) {
            return false;
        }

        recorded.settled = false;
        return Update(Values(Vec2d(100.0, 100.0)), rock);
    }

    // 지형이 TerrainGround에도 그리게 하고 그것을 담는 볼륨을 넣는다. 볼륨은 X축으로 tilt
    // 라디안만큼 기운다.
    bool Paint(double tilt = 0.0) noexcept {
        paints = true;
        render::RenderVirtualTextureVolumeDesc desc;
        desc.texture = ground[0];
        desc.localToWorld.scale = Vec3d(20000.0, 20000.0, 20000.0);
        desc.localToWorld.rotation = Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), tilt);
        desc.order = scene->NextVirtualTextureVolumeOrder();
        auto added = scene->AddVirtualTextureVolume(desc);
        volume = added ? added.Value() : render::RenderVirtualTextureVolumeId{};
        return !volume.IsNull();
    }

    // 고친 곳이 component 전체인가다.
    bool RedrawsAll() const noexcept {
        return updates == 1 && edit.min == IntVec2(0, 0) && edit.max == IntVec2(3, 3);
    }

    // 한 프레임을 보내고, 기록자를 한 번도 부르지 않았는가다.
    bool StaysQuiet() noexcept {
        recorded.ClearCounts();
        return Step() && recorded.adds + recorded.sets + recorded.moves + recorded.removes == 0;
    }

    // 엔진 기본 머티리얼도 장면이 늘 잡으므로 사용자를 셀 때 뺀다.
    bool IsMeasured(AssetId material) noexcept {
        const FakeResources::Entry* const entry = resources.Find(material);
        return entry != nullptr && entry->users > 0 && entry->unmeasuredUsers == 0;
    }

    const SceneMaterialRef grass[1] = {SceneMaterialRef(GrassMaterial)};
    const SceneMaterialRef rock[1] = {SceneMaterialRef(RockMaterial)};
    const SceneMaterialRef grassAndRock[2] = {SceneMaterialRef(GrassMaterial),
                                              SceneMaterialRef(RockMaterial)};
    AssetId grassTextures[1] = {GrassTexture};
    AssetId rockTextures[2] = {RockTexture, GrassTexture};
    AssetId defaultTextures[1] = {TerrainDefaultTexture};
    RenderTerrainScene* terrain = nullptr;
    SlotHandle heightmap;
    SlotHandle component;
    usize adds = 0;
    usize updates = 0;
    uint32 pendingLoads = 0;
    // 마지막 값 교체의 것이다.
    bool redrawsOnly = false;
    render::RenderTerrainVirtualTextureEdit edit;
    const render::RenderVirtualTextureId ground[1] = {
        render::RenderVirtualTextureId{TerrainGround}};
    bool paints = false;
    render::RenderVirtualTextureVolumeId volume;
};

} // namespace render_scene_terrain_texture_use_tests_file

using namespace render_scene_terrain_texture_use_tests_file;

// component 하나가 사용자 하나다. UV 0의 계수는 칸의 긴 쪽 길이다. 머티리얼은 크기를 잰다고 알리고
// 잡는다. 바뀐 것이 없으면 아무것도 부르지 않는다.
TEST(WorldIntegration_TerrainTextureUsesQuadLength) {
    TerrainUseRig rig;
    REQUIRE(rig.Open() && rig.Add(Vec2d(-100.0, 50.0), rig.grassAndRock));
    REQUIRE(rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 1);
    const RecordedTextureUses::User& user = *rig.recorded.Live();
    CHECK(user.world == rig.scene->TextureWorld() && user.uses.Size() == 2);
    CHECK(rig.recorded.Measures(GrassTexture, 100.0f) &&
          rig.recorded.Measures(RockTexture, 100.0f));
    CHECK(user.place.bounds.min == Vec3d(-150.0, -150.0, -10.0) &&
          user.place.bounds.max == Vec3d(150.0, 150.0, 10.0) && user.place.margin == 0.0f);
    CHECK(rig.IsMeasured(GrassMaterial) && rig.IsMeasured(RockMaterial));
    CHECK(rig.StaysQuiet());

    // 세로가 더 길면 세로다.
    REQUIRE(rig.Update(rig.Values(Vec2d(50.0, 300.0)), rig.grassAndRock) && rig.Step());
    CHECK(rig.recorded.Measures(GrassTexture, 300.0f));
}

// 표본 배율로 나눈다. UV 1은 높이에 달려 재지 않으므로 모든 mip이다.
TEST(WorldIntegration_TerrainTextureUsesChannels) {
    TerrainUseRig rig;
    REQUIRE(rig.Open());
    const MaterialTextureScale scales[2] = {{.texture = 0, .uvChannel = 1, .scale = 1.0},
                                            {.texture = 1, .uvChannel = 0, .scale = 0.25}};
    rig.resources.Ensure(RockMaterial).textureScales = scales;
    REQUIRE(rig.Add(Vec2d(100.0, 100.0), rig.rock) && rig.Step());
    const TextureUse* const rock = rig.recorded.UseOf(RockTexture);
    REQUIRE(rock != nullptr);
    CHECK(rock->kind == TextureUseKind::FullMips);
    CHECK(rig.recorded.Measures(GrassTexture, 400.0f));
}

// 값 교체: 자리만 바뀌면 자리만 옮긴다. 칸의 길이가 바뀌면 목록을 다시 적는다. 머티리얼이 바뀌면 새
// 사용자가 옛 사용자를 대신한다.
TEST(WorldIntegration_TerrainTextureUsesFollowUpdates) {
    TerrainUseRig rig;
    REQUIRE(rig.Open() && rig.Add(Vec2d(100.0, 100.0), rig.grass) && rig.Step());
    rig.recorded.ClearCounts();
    REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0), 500.0), rig.grass) && rig.Step());
    CHECK(rig.recorded.moves == 1 && rig.recorded.sets == 0 && rig.recorded.adds == 0);
    CHECK(rig.recorded.Live()->place.bounds.min.x == 350.0);

    // 같은 값을 다시 주면 부르지 않는다.
    REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0), 500.0), rig.grass));
    CHECK(rig.StaysQuiet());

    REQUIRE(rig.Update(rig.Values(Vec2d(200.0, 100.0), 500.0), rig.grass) && rig.Step());
    CHECK(rig.recorded.sets == 1 && rig.recorded.Measures(GrassTexture, 200.0f));
    REQUIRE(rig.Update(rig.Values(Vec2d(200.0, 100.0), 500.0), rig.rock) && rig.Step());
    CHECK(rig.recorded.adds == 1 && rig.recorded.removes == 1 && rig.recorded.sets == 1);
    CHECK(rig.recorded.LiveCount() == 1 && rig.recorded.Measures(RockTexture, 200.0f));
    CHECK(rig.StaysQuiet());
}

// 거리 배율은 화면에 필요한 크기에만 곱한다. 가상 텍스처의 페이지에 필요한 크기는 그대로다. 배율만
// 바뀌면 그 목록만 다시 적는다.
TEST(WorldIntegration_TerrainTextureUsesStreamingMultiplier) {
    TerrainUseRig rig;
    REQUIRE(rig.Open() && rig.Paint());
    render::TerrainRenderDesc desc = rig.Values(Vec2d(100.0, 100.0));
    desc.streamingDistanceMultiplier = 2.5f;
    REQUIRE(rig.Add(Vec2d(100.0, 100.0), rig.grass) && rig.Update(desc, rig.grass) && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 2);
    CHECK(rig.recorded.Measures(GrassTexture, 250.0f, 1 - rig.recorded.PageUser()));
    CHECK(rig.recorded.Fixes(GrassTexture, TerrainPageSize));

    rig.recorded.ClearCounts();
    desc.streamingDistanceMultiplier = 0.5f;
    REQUIRE(rig.Update(desc, rig.grass) && rig.Step());
    CHECK(rig.recorded.sets == 1 &&
          rig.recorded.Measures(GrassTexture, 50.0f, 1 - rig.recorded.PageUser()));
    CHECK(rig.recorded.Fixes(GrassTexture, TerrainPageSize));

    // 0이면 가장 작은 mip만 요구한다. 기록할 수 있는 가장 작은 계수다(RenderSceneTextureUses.cpp의
    // SmallestTexelFactor).
    desc.streamingDistanceMultiplier = 0.0f;
    REQUIRE(rig.Update(desc, rig.grass) && rig.Step());
    CHECK(rig.recorded.Measures(GrassTexture, 1.0e-6f, 1 - rig.recorded.PageUser()));
    CHECK(rig.recorded.Fixes(GrassTexture, TerrainPageSize));
}

// 새 머티리얼을 기다리는 동안 렌더러는 앞 값을 그린다. 기록도 그때까지 앞의 것이다.
TEST(WorldIntegration_TerrainTextureUsesWaitForMaterials) {
    TerrainUseRig rig;
    REQUIRE(rig.Open());
    rig.resources.Ensure(GrassMaterial).state = MaterialRenderState::Loading;
    REQUIRE(rig.Add(Vec2d(100.0, 100.0), rig.grass) && rig.Step());
    CHECK(rig.recorded.LiveCount() == 0);
    rig.resources.Ensure(GrassMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.LiveCount() == 1 && rig.recorded.UseOf(GrassTexture) != nullptr);

    rig.resources.Ensure(RockMaterial).state = MaterialRenderState::Loading;
    REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0)), rig.rock) && rig.Step());
    CHECK(rig.recorded.UseOf(RockTexture) == nullptr &&
          rig.recorded.UseOf(GrassTexture) != nullptr);
    rig.resources.Ensure(RockMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.UseOf(RockTexture) != nullptr);
}

// 준비하지 못한 머티리얼은 엔진 기본 머티리얼로 그린다. 고쳐 저장하면 그 머티리얼의 것으로 바뀐다.
TEST(WorldIntegration_TerrainTextureUsesFailedMaterial) {
    TerrainUseRig rig;
    REQUIRE(rig.Open());
    rig.resources.Ensure(GrassMaterial).state = MaterialRenderState::Failed;
    REQUIRE(rig.Add(Vec2d(100.0, 100.0), rig.grass) && rig.Step());
    CHECK(rig.recorded.UseOf(TerrainDefaultTexture) != nullptr &&
          rig.recorded.UseOf(GrassTexture) == nullptr);

    // 엔진 기본 머티리얼의 새 판도 따른다.
    rig.SetMaterial(EngineDefaultSurfaceMaterialId, rig.rockTextures, MaterialRenderState::Ready);
    rig.resources.listedMaterials[0] = EngineDefaultSurfaceMaterialId;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.UseOf(TerrainDefaultTexture) == nullptr &&
          rig.recorded.UseOf(RockTexture) != nullptr);
    rig.SetMaterial(EngineDefaultSurfaceMaterialId, rig.defaultTextures,
                    MaterialRenderState::Ready);
    rig.resources.refilledMaterials[0] = EngineDefaultSurfaceMaterialId;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.UseOf(TerrainDefaultTexture) != nullptr);

    rig.resources.Ensure(GrassMaterial).state = MaterialRenderState::Ready;
    rig.resources.listedMaterials[0] = GrassMaterial;
    REQUIRE(rig.Step());
    REQUIRE(rig.Step());
    CHECK(rig.recorded.UseOf(TerrainDefaultTexture) == nullptr &&
          rig.recorded.UseOf(GrassTexture) != nullptr);
}

// 머티리얼의 새 판과, 텍스처만 다시 채운 판은 목록을 다시 적는다. 다른 머티리얼의 것은 상관없다.
TEST(WorldIntegration_TerrainTextureUsesNewMaterialVersion) {
    TerrainUseRig rig;
    REQUIRE(rig.Open() && rig.Add(Vec2d(100.0, 100.0), rig.grass) && rig.Step());
    rig.SetMaterial(GrassMaterial, rig.rockTextures, MaterialRenderState::Ready);
    rig.resources.listedMaterials[0] = GrassMaterial;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.UseOf(RockTexture) != nullptr);

    rig.SetMaterial(GrassMaterial, rig.grassTextures, MaterialRenderState::Ready);
    rig.resources.refilledMaterials[0] = GrassMaterial;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.UseOf(RockTexture) == nullptr &&
          rig.recorded.UseOf(GrassTexture) != nullptr);

    rig.recorded.ClearCounts();
    rig.resources.refilledMaterials[0] = RockMaterial;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.sets == 0 && rig.recorded.adds == 0);
}

// 지우면 기록도 뺀다. 자리를 다시 쓰는 component는 새 사용자다. 연결을 떼도 남지 않는다
// (TextureUseRig의 소멸자가 본다).
TEST(WorldIntegration_TerrainTextureUsesRemoved) {
    TerrainUseRig rig;
    REQUIRE(rig.Open() && rig.Add(Vec2d(100.0, 100.0), rig.grass) && rig.Step());
    rig.terrain->RemoveComponent(rig.component);
    CHECK(rig.recorded.LiveCount() == 0);
    REQUIRE(rig.Step());
    REQUIRE(rig.Add(Vec2d(100.0, 100.0), rig.rock) && rig.Step());
    CHECK(rig.recorded.LiveCount() == 1 && rig.recorded.UseOf(RockTexture) != nullptr);
}

// 적지 못하면 다음 프레임에 다시 적는다.
TEST(WorldIntegration_TerrainTextureUsesRetryFailure) {
    TerrainUseRig rig;
    REQUIRE(rig.Open() && rig.Add(Vec2d(100.0, 100.0), rig.grass));
    rig.recorded.failure = ErrorCode::OutOfMemory;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.LiveCount() == 0);
    rig.recorded.failure = ErrorCode::None;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.LiveCount() == 1);

    rig.recorded.failure = ErrorCode::OutOfMemory;
    REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0), 500.0), rig.rock) && rig.Step());
    CHECK(rig.recorded.UseOf(RockTexture) == nullptr);
    rig.recorded.failure = ErrorCode::None;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.UseOf(RockTexture) != nullptr &&
          rig.recorded.Live()->place.bounds.min.x == 350.0);
}

// 다른 머티리얼로 바꾸는 값은 새 텍스처가 올라온 뒤에 보낸다. 기다리는 동안 옛 사용자와 새 사용자가
// 함께 있고, 렌더러가 새 값을 받아야 옛 사용자를 뺀다.
TEST(WorldIntegration_TerrainTextureWaitReplacesMaterial) {
    TerrainUseRig rig;
    REQUIRE(rig.ReplaceUnsettled());
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(rig.Step());
        CHECK(rig.updates == 0 && rig.pendingLoads >= 1 && rig.recorded.LiveCount() == 2);
        CHECK(rig.recorded.UseOf(RockTexture, 0) == nullptr &&
              rig.recorded.UseOf(RockTexture, 1) != nullptr);
    }

    // 기다리는 중에 온 값과 머티리얼은 새 사용자에 적는다.
    const SceneMaterialRef fallback[1] = {SceneMaterialRef(EngineDefaultSurfaceMaterialId)};
    REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0), 500.0), rig.rock) && rig.Step());
    CHECK(rig.recorded.Live(0)->place.bounds.min.x == -150.0 &&
          rig.recorded.Live(1)->place.bounds.min.x == 350.0);
    REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0), 500.0), fallback) && rig.Step());
    CHECK(rig.recorded.UseOf(TerrainDefaultTexture, 1) != nullptr &&
          rig.recorded.UseOf(RockTexture, 1) == nullptr);
    REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0), 500.0), rig.rock) && rig.Step());
    CHECK(rig.updates == 0 && rig.recorded.LiveCount() == 2);

    // 거부된 packet의 값은 렌더러에 없다.
    rig.recorded.settled = true;
    REQUIRE(rig.Step(false));
    CHECK(rig.updates == 1 && rig.recorded.LiveCount() == 2);
    REQUIRE(rig.Step());
    CHECK(rig.updates == 1 && rig.pendingLoads == 0);
    CHECK(rig.recorded.LiveCount() == 1 && rig.recorded.UseOf(RockTexture) != nullptr);
    CHECK(rig.StaysQuiet() && rig.updates == 0);
}

// 처음 나타나는 지형, 머티리얼이 그대로인 값, 그리던 텍스처만 쓰는 머티리얼은 기다리지 않는다.
TEST(WorldIntegration_TerrainTextureWaitSkipsPlainValues) {
    TerrainUseRig rig;
    REQUIRE(rig.Open());
    rig.recorded.settled = false;
    REQUIRE(rig.Add(Vec2d(100.0, 100.0), rig.grass) && rig.Step());
    CHECK(rig.adds == 1);
    REQUIRE(rig.Update(rig.Values(Vec2d(300.0, 100.0)), rig.grass) && rig.Step());
    CHECK(rig.updates == 1 && rig.recorded.LiveCount() == 1);

    rig.SetMaterial(RockMaterial, rig.grassTextures, MaterialRenderState::Ready);
    REQUIRE(rig.Update(rig.Values(Vec2d(300.0, 100.0)), rig.rock) && rig.Step());
    CHECK(rig.updates == 1 && rig.recorded.LiveCount() == 1);

    // 텍스처가 없는 머티리얼로 바꾸면 옛 텍스처의 쓰임도 없어진다.
    rig.SetMaterial(GrassMaterial, {}, MaterialRenderState::Ready);
    REQUIRE(rig.Update(rig.Values(Vec2d(300.0, 100.0)), rig.grass) && rig.Step());
    CHECK(rig.updates == 1);
    REQUIRE(rig.Step());
    CHECK(rig.recorded.UseOf(GrassTexture) == nullptr);
}

// 런타임 머티리얼의 텍스처를 바꾸면 그리는 지형과 기다리는 지형 모두 새 텍스처를 적는다.
TEST(WorldIntegration_TerrainTextureUsesFollowRuntimeMaterial) {
    TerrainUseRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    REQUIRE(rig.Open());
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    for (const AssetId texture : {FirstTexture, SecondTexture}) {
        FakeResources::Entry& entry = rig.resources.Ensure(texture);
        entry.textureState = TextureRenderState::Ready;
        entry.dimension = graphics::TextureDimension::Texture2D;
        entry.textureWidth = entry.textureHeight = 64;
    }

    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    const auto setTexture = [&](AssetId texture) noexcept {
        return store.SetTexture(id, parent.Named("Weights"), RuntimeMaterialTexture(texture))
            .IsOk();
    };
    const SceneMaterialRef runtime[1] = {SceneMaterialRef(id)};
    REQUIRE(setTexture(FirstTexture) && rig.Add(Vec2d(100.0, 100.0), runtime) && rig.Step() &&
            rig.Step());
    CHECK(rig.recorded.UseOf(FirstTexture) != nullptr);
    REQUIRE(setTexture(SecondTexture) && rig.Step());
    CHECK(rig.recorded.UseOf(SecondTexture) != nullptr &&
          rig.recorded.UseOf(FirstTexture) == nullptr);

    REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0)), rig.grass) && rig.Step() && rig.Step());
    REQUIRE(rig.recorded.UseOf(SecondTexture) == nullptr);
    rig.recorded.settled = false;
    REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0)), runtime) && rig.Step() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 2 && rig.recorded.UseOf(SecondTexture, 1) != nullptr);
    REQUIRE(setTexture(FirstTexture) && rig.Step());
    CHECK(rig.updates == 0 && rig.recorded.UseOf(FirstTexture, 1) != nullptr &&
          rig.recorded.UseOf(SecondTexture, 1) == nullptr);
}

// 끝내 올라오지 않으면 상한까지만 기다린다. 기다리는 중에 다시 바꿔도 처음부터 세지 않는다. 바꾼
// 뒤의 다음 교체는 새로 센다.
TEST(WorldIntegration_TerrainTextureWaitLimit) {
    TerrainUseRig rig;
    REQUIRE(rig.ReplaceUnsettled());
    for (uint32 frame = 0; frame < TerrainWaitFrames; ++frame) {
        if (frame == TerrainWaitFrames / 2) {
            REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0)), rig.grassAndRock));
        }

        REQUIRE(rig.Step());
        REQUIRE(rig.updates == 0);
    }

    REQUIRE(rig.Step());
    CHECK(rig.updates == 1 && rig.recorded.LiveCount() == 1);

    AssetId moreTextures[1] = {TerrainDefaultTexture};
    rig.SetMaterial(GrassMaterial, moreTextures, MaterialRenderState::Ready);
    REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0)), rig.grass) && rig.Step());
    CHECK(rig.updates == 0 && rig.recorded.LiveCount() == 2);
}

// 기다리는 중에 그리던 머티리얼로 되돌리면 바로 보내고 새 사용자를 뺀다. 기다리는 중에 지워도 둘 다
// 뺀다.
TEST(WorldIntegration_TerrainTextureWaitRevert) {
    TerrainUseRig rig;
    REQUIRE(rig.ReplaceUnsettled() && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 2);
    REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0), 500.0), rig.grass) && rig.Step());
    CHECK(rig.updates == 1 && rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.UseOf(RockTexture) == nullptr &&
          rig.recorded.Live()->place.bounds.min.x == 350.0);

    REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0)), rig.rock) && rig.Step());
    REQUIRE(rig.recorded.LiveCount() == 2);
    rig.terrain->RemoveComponent(rig.component);
    CHECK(rig.recorded.LiveCount() == 0);
}

// 페이지의 크기는 칸의 길이를 볼륨의 texel로 나눈 것이다. 볼륨이 기울면 texel이 수평으로 더 짧은
// 길이를 덮으므로 커지고, 수직이면 모든 mip이다.
TEST(WorldIntegration_TerrainPageTexturesFollowVolumes) {
    constexpr double Third = math::Pi<double> / 3.0;
    for (const double tilt : {0.0, Third}) {
        TerrainUseRig rig;
        REQUIRE(rig.Open() && rig.Paint(tilt) && rig.Add(Vec2d(50.0, 100.0), rig.grassAndRock));
        REQUIRE(rig.Step() && rig.adds == 1 && rig.recorded.LiveCount() == 2);
        const double size = tilt == 0.0 ? TerrainPageSize : TerrainPageSize * 2.0;
        CHECK(rig.recorded.Fixes(GrassTexture, size) && rig.recorded.Fixes(RockTexture, size));
        CHECK(rig.recorded.Measures(GrassTexture, 100.0f, 1 - rig.recorded.PageUser()));
        CHECK(rig.StaysQuiet() && rig.updates == 0);

        rig.scene->RemoveVirtualTextureVolume(rig.volume);
        REQUIRE(rig.Step());
        CHECK(rig.recorded.LiveCount() == 1);
        REQUIRE(rig.Paint(math::Pi<double> / 2.0) && rig.Step());
        const TextureUse* const use = rig.recorded.UseOf(GrassTexture, rig.recorded.PageUser());
        REQUIRE(use != nullptr);
        CHECK(use->texelFactor > 1.0e9f);
        rig.terrain->RemoveComponent(rig.component);
        REQUIRE(rig.Step() && rig.Step());
        CHECK(rig.recorded.LiveCount() == 0);
    }
}

// 값 교체와 머티리얼의 새 판을 따른다. 머티리얼을 바꾸는 동안에는 렌더러가 그리는 옛 머티리얼의
// 것이다.
TEST(WorldIntegration_TerrainPageTexturesFollowValues) {
    TerrainUseRig rig;
    REQUIRE(rig.Open() && rig.Paint() && rig.Add(Vec2d(100.0, 100.0), rig.grass) && rig.Step());
    REQUIRE(rig.Update(rig.Values(Vec2d(200.0, 100.0), 500.0), rig.grass) && rig.Step());
    CHECK(rig.recorded.Fixes(GrassTexture, TerrainPageSize * 2.0));
    CHECK(rig.recorded.Live(rig.recorded.PageUser())->place.bounds.min.x == 350.0);

    rig.recorded.settled = false;
    REQUIRE(rig.Update(rig.Values(Vec2d(200.0, 100.0), 500.0), rig.rock));
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(rig.Step());
        CHECK(rig.updates == 0 && rig.recorded.LiveCount() == 3);
        CHECK(rig.recorded.UseOf(RockTexture, rig.recorded.PageUser()) == nullptr);
    }

    rig.recorded.settled = true;
    REQUIRE(rig.Step() && rig.updates == 1 && rig.Step());
    CHECK(rig.recorded.LiveCount() == 2 && rig.recorded.Fixes(RockTexture, TerrainPageSize * 2.0));

    // 출력을 잃은 새 판이다.
    rig.resources.Ensure(RockMaterial).drawsVirtualTextures = false;
    rig.resources.listedMaterials[0] = RockMaterial;
    REQUIRE(rig.Step() && rig.Step());
    CHECK(rig.recorded.LiveCount() == 2 && rig.recorded.PageUser() == 2);
}

// 텍스처가 선명해지면 component 전체의 페이지만 한 번 다시 그린다. 거부되면 다시 보내고, 같은
// 프레임에 온 다른 값은 페이지만의 교체가 아니다.
TEST(WorldIntegration_TerrainPageTexturesRedrawOnce) {
    TerrainUseRig rig;
    REQUIRE(rig.Open() && rig.Paint() && rig.Add(Vec2d(100.0, 100.0), rig.grass) && rig.Step());
    REQUIRE(rig.StaysQuiet() && rig.updates == 0);
    const usize page = rig.recorded.PageUser();
    REQUIRE(page < 2);
    rig.recorded.MarkSharper(1 - page);
    REQUIRE(rig.Step());
    CHECK(rig.updates == 0);

    rig.recorded.MarkSharper(page);
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Step(accepted));
        CHECK(rig.RedrawsAll() && rig.redrawsOnly && !rig.edit.movesSurface);
    }

    CHECK(rig.StaysQuiet() && rig.updates == 0);

    // 높이를 고친 프레임이다.
    const uint8 texel[4] = {};
    rig.recorded.MarkSharper(page);
    REQUIRE(rig.terrain->UpdateTextureRegion(rig.heightmap, 0, 1, 1, 1, 1, texel));
    REQUIRE(rig.Step());
    CHECK(rig.RedrawsAll() && !rig.redrawsOnly && rig.edit.movesSurface);

    // 값 교체와 겹친 프레임이다.
    rig.recorded.MarkSharper(page);
    REQUIRE(rig.Update(rig.Values(Vec2d(100.0, 100.0), 500.0), rig.grass) && rig.Step());
    CHECK(rig.RedrawsAll() && !rig.redrawsOnly);
    CHECK(rig.StaysQuiet() && rig.updates == 0);

    // 추가가 거부된 동안 선명해지면 다시 보내는 추가가 전체를 그린다. 따로 다시 그리지 않는다.
    TerrainUseRig refused;
    REQUIRE(refused.Open() && refused.Paint() && refused.Add(Vec2d(100.0, 100.0), refused.grass));
    REQUIRE(refused.Step(false) && refused.adds == 1);
    REQUIRE(refused.recorded.PageUser() < refused.recorded.LiveCount());
    refused.recorded.MarkSharper(refused.recorded.PageUser());
    REQUIRE(refused.Step());
    CHECK(refused.adds == 1 && refused.updates == 0);
    CHECK(refused.StaysQuiet() && refused.updates == 0);
}

} // namespace rocks::test
