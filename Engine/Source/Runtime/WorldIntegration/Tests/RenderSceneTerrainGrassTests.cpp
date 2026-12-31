#include "RenderSceneTestSupport.h"

#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/RenderTerrainGrassMap.h>
#include <TestSupport/Test.h>
#include <World/Terrain/RenderTerrainScene.h>

// 지형 grass map 요청 시험이다(Docs/Design/Renderer 55.7절 TNR10): 요청한 데이터가 렌더러에 있는
// packet에만 싣고, 그사이 무엇이든 바뀌면 NotReady로 끝내며, 요청 하나에 결과가 꼭 하나 나온다.
namespace rocks::test {

namespace render_scene_terrain_grass_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr uint32 GrassTextureSize = 4;
constexpr uint32 GrassVerts = 4;
constexpr usize GrassTextureBytes = GrassTextureSize * GrassTextureSize * 4;
constexpr uint32 GrassWeights = 2;
// 결과가 없거나 하나가 아니라는 답이다(grass map의 오류로는 나오지 않는다).
constexpr ErrorCode NoOnlyResult = ErrorCode::Unsupported;

// 지형 component 하나가 렌더러에 간 장면이다.
struct GrassRig {
    bool Begin(MaterialRenderState state = MaterialRenderState::Ready) noexcept {
        if (!rig.Begin()) {
            return false;
        }

        terrain = rig.world->GetRenderTerrainScene();
        Material().state = state;
        auto made = terrain->AddTexture({GrassTextureSize, GrassTextureSize, 1}, pixels);
        if (!made) {
            return false;
        }

        texture = made.Value();
        return AddComponent();
    }

    FakeResources::Entry& Material() noexcept {
        return rig.resources.Ensure(MaterialAsset);
    }

    render::TerrainRenderDesc Values(double x) const noexcept {
        static const uint8 lods[2] = {0, 0};
        render::TerrainRenderDesc desc;
        desc.componentSizeQuads = GrassVerts - 1;
        desc.subsectionSizeQuads = GrassVerts - 1;
        desc.numSubsections = 1;
        desc.localToWorld = Mat4d::Identity();
        desc.localToWorld.At(3, 0) = x;
        desc.localBounds.extent = Vec3d(1.5, 1.5, 1.0);
        desc.bounds.boxExtent = Vec3d(1.5, 1.5, 1.0);
        desc.heightmap = render::RenderTextureRef{texture};
        desc.lodToMaterial = lods;
        desc.lastLodIndex = 1;
        return desc;
    }

    bool AddComponent() noexcept {
        const SceneMaterialRef materials[1] = {SceneMaterialRef(MaterialAsset)};
        auto added = terrain->AddComponent(ObjectHandle{}, Values(0.0), materials);
        component = added ? added.Value() : SlotHandle{};
        return added.IsOk();
    }

    bool Update(double x) noexcept {
        const SceneMaterialRef materials[1] = {SceneMaterialRef(MaterialAsset)};
        return terrain->UpdateComponent(component, Values(x), materials).IsOk();
    }

    uint32 Request() noexcept {
        auto request = terrain->RequestGrassMap(component, {.weightCount = GrassWeights});
        return request ? request.Value() : 0u;
    }

    // 한 프레임을 보내고 실린 요청 수를 돌려준다(실패면 큰 수).
    usize Send(bool accepted = true) noexcept {
        RenderSceneFrame frame;
        if (!rig.Frame(frame) || frame.packets.Size() != 1) {
            return 1000;
        }

        const usize count = frame.packets[0].terrainGrassMaps.Size();
        if (count != 0) {
            sent = frame.packets[0].terrainGrassMaps[0];
        }

        rig.connection->Commit(accepted);
        return count;
    }

    // 렌더 lane처럼 결과를 게시하고 호스트처럼 통지를 넘긴다.
    bool Answer(uint32 request, ErrorCode error, usize bytes) noexcept {
        Array<uint8> image(rig.allocator);
        if (!image.TryResize(bytes)) {
            return false;
        }

        for (usize index = 0; index < bytes; ++index) {
            image[index] = static_cast<uint8>(index);
        }

        auto blob = render::RenderBlob::TryCopy(rig.allocator, image.View());
        return blob &&
               rig.lane
                   .PostReadbackResult(Move(blob.Value()),
                                       render::EncodeTerrainGrassMapTag({request, error}))
                   .IsOk() &&
               PassNotices();
    }

    bool PassNotices() noexcept {
        Array<render::RenderNotice> notices(rig.allocator);
        if (!rig.lane.Notices().TakeAll(notices)) {
            return false;
        }

        rig.connection->DeliverResults(notices.View());
        return true;
    }

    // 결과가 하나뿐이고 request의 것이면 그 오류다. 아니면 NoOnlyResult다.
    ErrorCode TakeOnly(uint32 request) noexcept {
        if (!terrain->TakeGrassMap(result) || result.request != request) {
            return NoOnlyResult;
        }

        SceneTerrainGrassMap extra(rig.allocator);
        return terrain->TakeGrassMap(extra) ? NoOnlyResult : result.error;
    }

    static constexpr usize ImageBytes = usize{GrassVerts} * GrassVerts * 4;

    SceneRig rig;
    RenderTerrainScene* terrain = nullptr;
    uint8 pixels[GrassTextureBytes] = {};
    SlotHandle texture;
    SlotHandle component;
    render::RenderTerrainGrassMapRequest sent;
    SceneTerrainGrassMap result{rig.allocator};
};

} // namespace render_scene_terrain_grass_tests_file

using namespace render_scene_terrain_grass_tests_file;

// component의 추가와 같은 packet에 실리고, 거부되면 다음 packet에 다시 실리며, 결과를 푼다.
TEST(WorldIntegration_TerrainGrassMapGoesWithItsComponent) {
    GrassRig grass;
    REQUIRE(grass.Begin());
    const uint32 request = grass.Request();
    REQUIRE(request != 0);
    CHECK(grass.Send(false) == 1);
    CHECK(grass.sent.request == request && grass.sent.weightCount == GrassWeights);
    CHECK(!grass.sent.readsPhysicalMaterial);
    CHECK(grass.sent.terrain.slot == grass.component);
    // 거부된 packet의 요청에는 결과가 없다.
    CHECK(grass.TakeOnly(request) == NoOnlyResult);
    CHECK(grass.Send() == 1);
    // 받아들인 요청은 다시 싣지 않는다.
    CHECK(grass.Send() == 0);
    CHECK(!grass.terrain->TakeGrassMap(grass.result));

    REQUIRE(grass.Answer(request, ErrorCode::None, GrassRig::ImageBytes));
    REQUIRE(grass.TakeOnly(request) == ErrorCode::None);
    REQUIRE(grass.result.heights.Size() == GrassVerts * GrassVerts);
    REQUIRE(grass.result.weights.Size() == GrassWeights * GrassVerts * GrassVerts);
    // 장 0의 texel은 높이 상위, 하위, weight 1, weight 0이다.
    CHECK(grass.result.heights[1] == (4 << 8 | 5));
    CHECK(grass.result.weights[1] == 7 && grass.result.weights[GrassVerts * GrassVerts + 1] == 6);
    // 보낸 뒤의 바뀜은 결과를 막지 않는다(결과는 요청한 때의 데이터 것이다).
    const uint32 second = grass.Request();
    CHECK(second != request);
    CHECK(grass.Send() == 1);
    REQUIRE(grass.Update(100.0));
    REQUIRE(grass.Answer(second, ErrorCode::None, GrassRig::ImageBytes));
    CHECK(grass.TakeOnly(second) == ErrorCode::None);
}

// 요청과 packet 사이에 값, 텍스처, component 가운데 하나라도 바뀌면 NotReady다.
TEST(WorldIntegration_TerrainGrassMapRefusesChangedData) {
    GrassRig grass;
    REQUIRE(grass.Begin());
    CHECK(grass.Send() == 0);

    uint32 request = grass.Request();
    REQUIRE(grass.Update(100.0));
    CHECK(grass.Send() == 0);
    CHECK(grass.TakeOnly(request) == ErrorCode::NotReady);

    request = grass.Request();
    const uint8 texel[4] = {1, 2, 3, 4};
    REQUIRE(grass.terrain->UpdateTextureRegion(grass.texture, 0, 0, 0, 1, 1, texel));
    CHECK(grass.Send() == 0);
    CHECK(grass.TakeOnly(request) == ErrorCode::NotReady);

    // 거부된 packet 뒤에 바뀌어도 같다.
    request = grass.Request();
    CHECK(grass.Send(false) == 1);
    REQUIRE(grass.Update(200.0));
    CHECK(grass.Send() == 0);
    CHECK(grass.TakeOnly(request) == ErrorCode::NotReady);

    // 바뀐 값이 간 뒤의 요청은 된다.
    request = grass.Request();
    CHECK(grass.Send() == 1);
    REQUIRE(grass.Answer(request, ErrorCode::NotFound, 0));
    CHECK(grass.TakeOnly(request) == ErrorCode::NotFound);
    CHECK(grass.result.heights.IsEmpty() && grass.result.weights.IsEmpty());

    // component를 빼고 같은 자리에 다시 넣어도 옛 요청은 그 component의 것이 아니다.
    request = grass.Request();
    grass.terrain->RemoveComponent(grass.component);
    REQUIRE(grass.AddComponent());
    CHECK(grass.Send() == 0);
    CHECK(grass.TakeOnly(request) == ErrorCode::NotReady);
}

// 머티리얼이 저장한 내용 그대로 그려질 때만 싣는다.
TEST(WorldIntegration_TerrainGrassMapWaitsForItsMaterial) {
    GrassRig grass;
    REQUIRE(grass.Begin(MaterialRenderState::Loading));
    // component가 아직 렌더러에 없다.
    uint32 request = grass.Request();
    CHECK(grass.Send() == 0);
    CHECK(grass.TakeOnly(request) == ErrorCode::NotReady);

    grass.Material().state = MaterialRenderState::Ready;
    grass.Material().refreshPending = true;
    request = grass.Request();
    CHECK(grass.Send() == 0);
    CHECK(grass.TakeOnly(request) == ErrorCode::NotReady);

    // 새 판이 실패해 옛 판으로 그리고 있으면 기다려도 되지 않는다.
    grass.Material().refreshPending = false;
    grass.Material().refreshFailed = true;
    request = grass.Request();
    CHECK(grass.Send() == 0);
    CHECK(grass.TakeOnly(request) == ErrorCode::DependencyFailed);

    // 새 판의 교체와 같은 packet이면 새 판으로 그린다.
    grass.Material().refreshFailed = false;
    grass.rig.resources.listedMaterials[0] = MaterialAsset;
    request = grass.Request();
    CHECK(grass.Send() == 1);
    REQUIRE(grass.Answer(request, ErrorCode::None, GrassRig::ImageBytes));
    CHECK(grass.TakeOnly(request) == ErrorCode::None);

    // 준비에 실패한 머티리얼은 엔진 기본 머티리얼로 그려지므로 받지 않는다.
    GrassRig failed;
    REQUIRE(failed.Begin(MaterialRenderState::Failed));
    request = failed.Request();
    CHECK(failed.Send() == 0);
    CHECK(failed.TakeOnly(request) == ErrorCode::DependencyFailed);
}

// 요청과 packet 사이에 머티리얼 에셋의 새 판이 보이면 요청한 때의 내용이 아니다.
TEST(WorldIntegration_TerrainGrassMapRefusesNewMaterialVersion) {
    GrassRig grass;
    REQUIRE(grass.Begin());
    CHECK(grass.Send() == 0);
    uint32 request = grass.Request();
    ++grass.Material().revision;
    CHECK(grass.Send() == 0);
    CHECK(grass.TakeOnly(request) == ErrorCode::NotReady);
    request = grass.Request();
    CHECK(grass.Send() == 1);
}

// 머티리얼의 텍스처도 저장한 내용 그대로여야 한다. 실패한 텍스처는 기다려도 오지 않는다.
TEST(WorldIntegration_TerrainGrassMapNeedsItsTextures) {
    GrassRig grass;
    REQUIRE(grass.Begin());
    FakeResources& resources = grass.rig.resources;
    // 첫 칸은 비어 있다.
    const AssetId assets[] = {AssetId{}, FlatAsset};
    REQUIRE(resources.AcquireTexture(FlatAsset, TextureUserKind::Streamed));
    render::RenderTextureRef slots[] = {{}, {resources.TextureSlot(FlatAsset)}};
    render::RenderMaterialDesc desc = resources.materialDesc;
    desc.textures = slots;
    desc.referencedTextureCount = 2;
    grass.Material().desc = &desc;
    grass.Material().textures = assets;
    const auto answer = [&grass]() noexcept {
        const uint32 request = grass.Request();
        return grass.Send() == 0 ? grass.TakeOnly(request) : ErrorCode::None;
    };
    FakeResources::Entry& texture = resources.Ensure(FlatAsset);
    texture.textureState = TextureRenderState::Loading;
    CHECK(answer() == ErrorCode::NotReady);
    texture.textureState = TextureRenderState::Uploading;
    CHECK(answer() == ErrorCode::NotReady);
    texture.textureState = TextureRenderState::Failed;
    CHECK(answer() == ErrorCode::DependencyFailed);
    texture.textureState = TextureRenderState::Ready;
    texture.textureRefreshing = true;
    CHECK(answer() == ErrorCode::NotReady);
    texture.textureRefreshing = false;
    texture.textureRefreshFailed = true;
    CHECK(answer() == ErrorCode::DependencyFailed);
    texture.textureRefreshFailed = false;
    // 차원이 달라져 비운 칸이다.
    slots[1] = {};
    CHECK(answer() == ErrorCode::DependencyFailed);
    // CPU 전용 텍스처는 원래 빈 칸으로 그린다.
    texture.textureState = TextureRenderState::CpuPlaceholder;
    CHECK(answer() == ErrorCode::None);
    texture.textureState = TextureRenderState::Ready;
    slots[1] = {resources.TextureSlot(FlatAsset)};
    CHECK(answer() == ErrorCode::None);
}

// 화면에는 그릴 수 있어도 덜 올라온 텍스처로는 그리지 않는다. 요청하는 동안 전체 mip을 요구하고,
// 요청이 끊기면 푼다.
TEST(WorldIntegration_TerrainGrassMapNeedsEveryMip) {
    GrassRig grass;
    REQUIRE(grass.Begin());
    FakeResources& resources = grass.rig.resources;
    const AssetId assets[] = {FlatAsset, FlatAsset};
    REQUIRE(resources.AcquireTexture(FlatAsset, TextureUserKind::Streamed));
    render::RenderTextureRef slots[] = {{resources.TextureSlot(FlatAsset)},
                                        {resources.TextureSlot(FlatAsset)}};
    render::RenderMaterialDesc desc = resources.materialDesc;
    desc.textures = slots;
    desc.referencedTextureCount = 2;
    grass.Material().desc = &desc;
    grass.Material().textures = assets;
    FakeResources::Entry& texture = resources.Ensure(FlatAsset);
    texture.textureState = TextureRenderState::Ready;
    texture.textureTailOnly = true;
    const auto fullUsers = [&texture]() noexcept { return texture.users - texture.streamedUsers; };
    REQUIRE(grass.Send() == 0);
    CHECK(fullUsers() == 0);
    // 같은 텍스처를 두 칸에서 읽고 여러 번 물어도 요구는 하나다.
    for (uint32 attempt = 0; attempt < 3; ++attempt) {
        const uint32 request = grass.Request();
        CHECK(grass.Send() == 0 && grass.TakeOnly(request) == ErrorCode::NotReady);
        CHECK(fullUsers() == 1);
    }

    // 다 올리지 못했다.
    texture.textureTailFailed = true;
    const uint32 failed = grass.Request();
    CHECK(grass.Send() == 0 && grass.TakeOnly(failed) == ErrorCode::DependencyFailed);
    texture.textureTailFailed = false;
    texture.textureTailOnly = false;
    (void)grass.Request();
    CHECK(grass.Send() == 1);

    // 마지막 요청 뒤 120프레임까지 잡고 있는다. 놓는 것은 다음 lane 표지 뒤다.
    for (uint32 frame = 0; frame < 120; ++frame) {
        REQUIRE(grass.Send() == 0);
    }

    REQUIRE(grass.rig.Settle());
    REQUIRE(grass.rig.connection->PendingReleases() == 0);
    CHECK(fullUsers() == 1);
    REQUIRE(grass.Send() == 0);
    REQUIRE(grass.rig.Settle());
    grass.rig.connection->Update();
    CHECK(fullUsers() == 0 && texture.streamedUsers == 1);
}

// 물리 머티리얼 번호를 청하면 마지막 장의 R이 번호로 온다. weight 없이도 청한다.
TEST(WorldIntegration_TerrainGrassMapReadsPhysicalMaterials) {
    GrassRig grass;
    REQUIRE(grass.Begin());
    auto asked = grass.terrain->RequestGrassMap(grass.component, {.readsPhysicalMaterial = true});
    REQUIRE(asked);
    CHECK(grass.Send() == 1);
    CHECK(grass.sent.weightCount == 0 && grass.sent.readsPhysicalMaterial);
    // 장이 하나뿐인 그림은 받지 않는다.
    REQUIRE(grass.Answer(asked.Value(), ErrorCode::None, GrassRig::ImageBytes));
    CHECK(grass.TakeOnly(asked.Value()) == ErrorCode::CorruptData);
    CHECK(grass.result.physicalMaterials.IsEmpty());

    asked = grass.terrain->RequestGrassMap(grass.component, {.readsPhysicalMaterial = true});
    REQUIRE(asked);
    CHECK(grass.Send() == 1);
    REQUIRE(grass.Answer(asked.Value(), ErrorCode::None, 2 * GrassRig::ImageBytes));
    REQUIRE(grass.TakeOnly(asked.Value()) == ErrorCode::None);
    CHECK(grass.result.weights.IsEmpty());
    REQUIRE(grass.result.heights.Size() == GrassVerts * GrassVerts);
    REQUIRE(grass.result.physicalMaterials.Size() == GrassVerts * GrassVerts);
    // 첫 행의 둘째 장은 texel GrassVerts부터다(Answer가 byte 번호로 채웠다).
    CHECK(grass.result.physicalMaterials[1] == (GrassVerts + 1) * 4);
}

// 잘못된 요청은 번호를 주지 않는다.
TEST(WorldIntegration_TerrainGrassMapRejectsBadRequests) {
    GrassRig grass;
    REQUIRE(grass.Begin());
    // 높이만 읽는 요청이다.
    CHECK(grass.terrain->RequestGrassMap(grass.component, {}).IsOk());
    CHECK(grass.terrain
              ->RequestGrassMap(grass.component, {.weightCount = render::TerrainGrassMapMaxWeights})
              .IsOk());
    CHECK(grass.terrain
              ->RequestGrassMap(grass.component,
                                {.weightCount = render::TerrainGrassMapMaxWeights + 1})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(grass.terrain->RequestGrassMap(SlotHandle{9, 1}, {.weightCount = 1}).Error() ==
          ErrorCode::StaleHandle);
}

// 취소, 잘못된 그림, 잃은 연결과 다른 장면의 결과다.
TEST(WorldIntegration_TerrainGrassMapGivesOneResultPerRequest) {
    GrassRig grass;
    REQUIRE(grass.Begin());
    // 취소한 요청은 싣기 전이든 뒤든 결과가 없고, 늦게 온 그림은 lane에서 치운다.
    grass.terrain->CancelGrassMap(grass.Request());
    CHECK(grass.Send() == 0);
    const uint32 cancelled = grass.Request();
    CHECK(grass.Send() == 1);
    grass.terrain->CancelGrassMap(cancelled);
    REQUIRE(grass.Answer(cancelled, ErrorCode::None, GrassRig::ImageBytes));
    CHECK(!grass.terrain->TakeGrassMap(grass.result));
    CHECK(grass.rig.lane.TakeReadback(1).Error() == ErrorCode::NotFound);

    // 크기가 다른 그림은 받지 않는다.
    uint32 request = grass.Request();
    CHECK(grass.Send() == 1);
    REQUIRE(grass.Answer(request, ErrorCode::None, GrassRig::ImageBytes - 4));
    CHECK(grass.TakeOnly(request) == ErrorCode::CorruptData);
    // 같은 결과가 또 와도 하나뿐이다.
    REQUIRE(grass.Answer(request, ErrorCode::None, GrassRig::ImageBytes));
    CHECK(!grass.terrain->TakeGrassMap(grass.result));

    // 연결이 떨어지면 보낸 것과 기다리는 것이 모두 끝나고, 새 요청은 받지 않는다.
    const uint32 sent = grass.Request();
    CHECK(grass.Send() == 1);
    const uint32 waiting = grass.Request();
    REQUIRE(grass.rig.scene->AttachConnection(nullptr));
    REQUIRE(grass.terrain->TakeGrassMap(grass.result));
    CHECK(grass.result.request == sent && grass.result.error == ErrorCode::NotReady);
    CHECK(grass.TakeOnly(waiting) == ErrorCode::NotReady);
    CHECK(grass.terrain->RequestGrassMap(grass.component, {.weightCount = 1}).Error() ==
          ErrorCode::NotFound);
}

// 장치를 잃으면 lane이 결과를 보내지 않는다. 보낸 것과 기다리는 것이 모두 NotReady로 끝난다.
TEST(WorldIntegration_TerrainGrassMapEndsWithTheDevice) {
    GrassRig grass;
    REQUIRE(grass.Begin());
    const uint32 sent = grass.Request();
    REQUIRE(grass.Send() == 1);
    const uint32 waiting = grass.Request();
    REQUIRE((sent != 0 && waiting != 0));
    grass.rig.device.InjectLost();
    REQUIRE(grass.PassNotices());
    REQUIRE(grass.terrain->TakeGrassMap(grass.result));
    CHECK(grass.result.request == sent && grass.result.error == ErrorCode::NotReady);
    CHECK(grass.TakeOnly(waiting) == ErrorCode::NotReady);
    // 그 뒤의 요청도 끝난다.
    const uint32 later = grass.Request();
    REQUIRE(grass.PassNotices());
    CHECK(grass.TakeOnly(later) == ErrorCode::NotReady);
}

} // namespace rocks::test
