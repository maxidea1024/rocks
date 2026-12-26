#include "RenderSceneTestSupport.h"
#include "TextureRenderCacheRig.h"

#include <RenderData/RenderTerrainDesc.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/Terrain/SceneTerrainTarget.h>
#include <WorldIntegration/Rendering/RenderTargetScene.h>

// 지형을 render target에 그리는 렌더 장면 접점의 시험이다(Docs/Design/Terrain 17.9.6절 "장면").
// lane에 올린 작업의 수와 대상의 상태를 본다. 그리는 내용은 RenderBase의 시험이 본다.
namespace rocks::test {

namespace render_scene_terrain_target_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr uint32 Texels = 4;

struct TargetRig {
    bool Begin() noexcept {
        if (!textures.ready || !textures.Start()) {
            return false;
        }

        // 대상의 텍스처는 진짜 캐시가 만든다.
        rig.resources.targetCache = textures.cache.Get();
        if (!rig.Begin()) {
            return false;
        }

        terrain = rig.world->GetRenderTerrainScene();
        texture = AddTexture();
        target = Create(RenderTargetTextureFormat::RGBA8);
        return !texture.IsNull() && !target.IsNull();
    }

    SlotHandle AddTexture() noexcept {
        const uint8 pixels[Texels * Texels * 4] = {};
        auto added = terrain->AddTexture({Texels, Texels, 1}, pixels);
        return added ? added.Value() : SlotHandle{};
    }

    RuntimeRenderTargetId Create(RenderTargetTextureFormat format) noexcept {
        RenderTargetTextureDesc desc;
        desc.sizeX = Texels;
        desc.sizeY = Texels;
        desc.format = format;
        auto created = rig.scene->RenderTargets().Create(desc);
        return created ? created.Value() : RuntimeRenderTargetId{};
    }

    Result<void> Draw(const RenderTargetRef& where, SlotHandle heightmap) noexcept {
        const SceneTerrainTargetComponent component{};
        const SceneTerrainTargetSource source{heightmap, 0};
        SceneTerrainTarget wanted;
        wanted.target = where;
        wanted.origin = Vec2d(-0.5, -0.5);
        wanted.right = Vec2d(Texels, 0.0);
        wanted.down = Vec2d(0.0, Texels);
        wanted.subsectionSizeQuads = Texels - 1;
        wanted.numSubsections = 1;
        wanted.components = Span<const SceneTerrainTargetComponent>(&component, 1);
        wanted.sources = Span<const SceneTerrainTargetSource>(&source, 1);
        return terrain->DrawToTarget(wanted);
    }

    // 장면 연결의 lane에 올린 작업의 수다.
    uint64 Posted() const noexcept {
        return rig.lane.Stats().tasksPosted;
    }

    bool IsWritten() noexcept {
        auto write = rig.scene->RenderTargets().WriteTarget(target);
        return write && write.Value().isWritten;
    }

    rocks::texture_cache_test::TextureRenderCacheRig textures;
    SceneRig rig;
    RenderTerrainScene* terrain = nullptr;
    SlotHandle texture;
    RuntimeRenderTargetId target;
};

} // namespace render_scene_terrain_target_tests_file

using namespace render_scene_terrain_target_tests_file;

// 그리기는 바로 lane에 가고 대상은 쓴 것이 된다. 부른 뒤에 텍스처를 빼도 된다.
TEST(WorldIntegration_RenderSceneTerrainDrawsToTarget) {
    TargetRig rig;
    REQUIRE(rig.Begin());
    CHECK(!rig.IsWritten());
    const uint64 posted = rig.Posted();
    REQUIRE(rig.Draw(rig.target, rig.texture));
    CHECK(rig.IsWritten() && rig.Posted() == posted + 1);
    // 텍스처를 놓는 일은 다음 packet 뒤라 그린 작업보다 늦다.
    rig.terrain->RemoveTexture(rig.texture);
    CHECK(rig.Posted() == posted + 1);
    CHECK(rig.Draw(rig.target, rig.texture).Error() == ErrorCode::StaleHandle);
}

// 실패하면 lane에 아무것도 가지 않고 대상도 쓰지 않은 그대로다.
TEST(WorldIntegration_RenderSceneTerrainTargetErrors) {
    TargetRig rig;
    REQUIRE(rig.Begin());
    const uint64 posted = rig.Posted();
    CHECK(rig.Draw(rig.target, SlotHandle{77, 1}).Error() == ErrorCode::StaleHandle);
    CHECK(rig.Draw(rig.target, SlotHandle{}).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.Draw(RenderTargetRef{}, rig.texture).Error() == ErrorCode::InvalidArgument);
    const RuntimeRenderTargetId unknown{{5, 9}, rig.rig.scene->RenderTargets().Store().StoreId()};
    CHECK(rig.Draw(unknown, rig.texture).Error() == ErrorCode::NotFound);
    const RuntimeRenderTargetId red = rig.Create(RenderTargetTextureFormat::R8);
    REQUIRE(!red.IsNull());
    CHECK(rig.Draw(red, rig.texture).Error() == ErrorCode::InvalidArgument);
    CHECK(!rig.IsWritten() && rig.Posted() == posted);

    // 연결이 없으면 할 수 없다.
    REQUIRE(rig.rig.scene->AttachConnection(nullptr));
    CHECK(rig.Draw(rig.target, rig.texture).Error() == ErrorCode::Unsupported);
}

} // namespace rocks::test
