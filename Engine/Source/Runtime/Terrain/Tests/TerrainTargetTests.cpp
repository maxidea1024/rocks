// 지형을 render target에 그리는 함수의 시험이다(Docs/Design/Terrain 17.9.6절 "Terrain" TN15r2).
// 가짜 렌더 장면이 받은 값을 본다: 범위, component의 자리와 텍스처, 이름으로 고른 channel, 숨긴
// component의 텍스처를 빌리고 놓는 것, region에 나뉜 지형, 오류.
#include <Core/Math/Rotator.h>
#include <Object/ObjectHandle.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "TerrainRenderSendTestSupport.h"

namespace rocks::test::terrain_target_tests_file {

using namespace rocks::test::terrain_render_send;

namespace {

constexpr double TargetTolerance = 1e-6;
constexpr IntVec2 TargetBases[] = {IntVec2{0, 0}, IntVec2{SendQuads, 0}};
constexpr RenderTargetRef TargetTexture{AssetId{Guid{0x7465737474617267ull, 1}}};

bool TargetNear(const Vec2d& left, const Vec2d& right) noexcept {
    const Vec2d difference = left - right;
    return difference.x * difference.x + difference.y * difference.y <=
           TargetTolerance * TargetTolerance;
}

// component 둘인 지형 하나가 렌더 연결에 있다.
struct TargetScene {
    TargetScene() noexcept {
        SendMust(rig.Ready());
        rig.scene.Connect();
        terrain = rig.Spawn(desc, TargetBases, components);
        heightmap = SendHeightmap(2);
        SendMust(SendAssignPair(rig.GetWorld(), terrain, components.View(), heightmap));
        SendMust(rig.Tick());
        terrains = rig.GetWorld().GetSubsystem<TerrainWorldSubsystem>();
        SendMust(terrains != nullptr);
    }

    // 텍스처 한 장에 layer 이름마다 channel 하나를 준 묶음을 넣는다.
    SharedPtr<TerrainRenderTexture> Paint(usize component, Span<const char* const> names) noexcept {
        Array<TerrainWeightmapAllocation> allocations(TerrainAllocator());
        for (usize index = 0; index < names.Size(); ++index) {
            TerrainWeightmapAllocation allocation(TerrainAllocator());
            allocation.layerName = rig.fixture.Intern(names[index]);
            allocation.channel = static_cast<int32>(names.Size() - 1 - index);
            SendMust(allocations.TryPushBack(Move(allocation)));
        }

        const SharedPtr<TerrainRenderTexture> texture = SendHeightmap(1);
        Array<SharedPtr<TerrainRenderTexture>> textures(TerrainAllocator());
        SendMust(textures.TryPushBack(texture));
        auto made = TerrainWeightmaps::Create(allocations.View(), Move(textures));
        SendMust(made);
        SendMust(rig.On(components[component], [&](TerrainComponent& value) noexcept {
            return value.SetWeightmaps(made.Value());
        }));
        SendMust(rig.Tick());
        return texture;
    }

    const SendFakeScene::TargetDraw& Last() const noexcept {
        return rig.scene.targetDraws[rig.scene.targetDraws.Size() - 1];
    }

    SendTerrain desc;
    SendRig rig;
    Array<ObjectHandle> components{TerrainAllocator()};
    ObjectHandle terrain{};
    SharedPtr<TerrainRenderTexture> heightmap;
    TerrainWorldSubsystem* terrains = nullptr;
    Guid guid{SendGuidHigh, 1};
};

} // namespace

// 범위를 비우면 로드된 정점의 상자를 반 칸 넓힌 것이다. 텍스처는 그리던 것을 함께 쓴다.
TEST(Terrain_TargetWholeHeightmap) {
    TargetScene test;
    REQUIRE(test.terrains->RenderHeightmap(test.guid, TargetTexture));
    REQUIRE(test.rig.scene.targetDraws.Size() == 1);
    const SendFakeScene::TargetDraw& draw = test.Last();
    CHECK(draw.wanted.target == TargetTexture && draw.wanted.layerCount == 0 &&
          draw.wanted.channels == TerrainHeightChannels::RedGreen);
    CHECK(draw.wanted.subsectionSizeQuads == SendQuads && draw.wanted.numSubsections == 1);
    CHECK(draw.wanted.origin == Vec2d(-0.5, -0.5) && draw.wanted.right == Vec2d(15.0, 0.0) &&
          draw.wanted.down == Vec2d(0.0, 8.0));
    REQUIRE(draw.components.Size() == 2 && draw.sources.Size() == 2);
    CHECK(draw.components[0].sectionBase == TargetBases[0] &&
          draw.components[1].sectionBase == TargetBases[1]);
    CHECK(draw.components[0].texelOffset == IntVec2(0, 0) &&
          draw.components[1].texelOffset == IntVec2(SendTexels, 0));
    CHECK(draw.sources[0].texture == test.heightmap->RenderTexture() &&
          draw.sources[1].texture == test.heightmap->RenderTexture());
    CHECK(test.heightmap->UserCount() == 2 && test.rig.scene.Count(SendCall::AddTexture) == 1);

    REQUIRE(
        test.terrains->RenderHeightmap(test.guid, TargetTexture, {}, TerrainHeightChannels::Red));
    CHECK(test.Last().wanted.channels == TerrainHeightChannels::Red);
    CHECK(test.rig.scene.unknownHandles == 0 && test.rig.logs.Errors() == 0);
    REQUIRE(test.rig.GetWorld().Shutdown());
}

// world의 범위는 지형의 정점 좌표가 된다. 옮기고 돌리고 늘인 지형에서도 LoadedTargetArea를 그대로
// 주면 전체와 같다.
TEST(Terrain_TargetAreaFollowsTheTerrain) {
    TargetScene test;
    REQUIRE(test.rig.GetWorld().With<Terrain>(test.terrain, [](Terrain& value) noexcept {
        const Rotator turn(0.0f, 90.0f, 0.0f);
        return value.GetWorld().With<SceneComponent>(
            value.SceneRootHandle(), [&turn](SceneComponent& root) noexcept {
                return root.SetRelativeTransform(Transform(Quatd(turn.ToQuaternion()),
                                                           Vec3d(1000.0, 2000.0, 300.0),
                                                           Vec3d(100.0, 100.0, 50.0)));
            });
    }));
    const Optional<TerrainTargetArea> whole = test.terrains->LoadedTargetArea(test.guid);
    REQUIRE(whole.HasValue());
    CHECK(whole->minimum == Vec2d(-0.5, -0.5) && whole->maximum == Vec2d(14.5, 7.5));
    REQUIRE(test.terrains->RenderHeightmap(test.guid, TargetTexture, *whole));
    CHECK(TargetNear(test.Last().wanted.origin, Vec2d(-0.5, -0.5)));
    CHECK(TargetNear(test.Last().wanted.right, Vec2d(15.0, 0.0)));
    CHECK(TargetNear(test.Last().wanted.down, Vec2d(0.0, 8.0)));

    // 지형의 X축은 world의 +Y다. world의 정사각형은 지형에서 90도 돌아 있다. 높이는 보지 않는다.
    TerrainTargetArea area;
    area.toWorld.translation = Vec3d(1000.0, 2000.0, 9999.0);
    area.minimum = Vec2d(-200.0, 100.0);
    area.maximum = Vec2d(0.0, 500.0);
    REQUIRE(test.terrains->RenderHeightmap(test.guid, TargetTexture, area));
    CHECK(TargetNear(test.Last().wanted.origin, Vec2d(1.0, 2.0)));
    CHECK(TargetNear(test.Last().wanted.right, Vec2d(0.0, -2.0)));
    CHECK(TargetNear(test.Last().wanted.down, Vec2d(4.0, 0.0)));
    REQUIRE(test.rig.GetWorld().Shutdown());
}

// 이름으로 고른 layer의 텍스처와 channel이 component마다 간다. 칠하지 않은 component에는 없다.
TEST(Terrain_TargetWeightsByName) {
    TargetScene test;
    const char* const first[] = {"grass", "rock"};
    const char* const second[] = {"rock"};
    const SharedPtr<TerrainRenderTexture> left = test.Paint(0, first);
    const SharedPtr<TerrainRenderTexture> right = test.Paint(1, second);
    const Name layers[] = {test.rig.fixture.Intern("rock"), test.rig.fixture.Intern("grass"),
                           test.rig.fixture.Intern("Hole"), test.rig.fixture.Intern("rock")};
    REQUIRE(test.terrains->RenderWeightmaps(test.guid, TargetTexture, layers));
    const SendFakeScene::TargetDraw& draw = test.Last();
    CHECK(draw.wanted.layerCount == 4);
    REQUIRE(draw.components.Size() == 2 && draw.sources.Size() == 8);
    CHECK(draw.components[1].texelOffset == IntVec2(0, 0));
    CHECK(draw.sources[0].texture == left->RenderTexture() && draw.sources[0].channel == 0);
    CHECK(draw.sources[1].texture == left->RenderTexture() && draw.sources[1].channel == 1);
    // 아무 데도 칠하지 않은 구멍은 오류가 아니라 0이다.
    CHECK(draw.sources[2].texture.IsNull());
    CHECK(draw.sources[3].texture == left->RenderTexture() && draw.sources[3].channel == 0);
    CHECK(draw.sources[4].texture == right->RenderTexture() && draw.sources[4].channel == 0);
    CHECK(draw.sources[5].texture.IsNull());
    CHECK(left->UserCount() == 1 && right->UserCount() == 1);

    REQUIRE(test.terrains->RenderWeightmap(test.guid, TargetTexture, layers[1]));
    CHECK(test.Last().wanted.layerCount == 1 && test.Last().sources.Size() == 2);

    // 주인의 목록에만 있는 layer도 0이다. 모르는 이름은 그리지 않고 알린다.
    const Name snow = test.rig.fixture.Intern("snow");
    const usize drawn = test.rig.scene.targetDraws.Size();
    CHECK(test.terrains->RenderWeightmap(test.guid, TargetTexture, snow).Error() ==
          ErrorCode::NotFound);
    CHECK(test.terrains->RenderWeightmap(test.guid, TargetTexture, Name{}).Error() ==
          ErrorCode::NotFound);
    CHECK(test.rig.scene.targetDraws.Size() == drawn && test.rig.logs.Errors() == 2);
    REQUIRE(test.rig.GetWorld().With<TerrainProxy>(
        test.terrain, [snow](TerrainProxy& proxy) noexcept -> Result<void> {
            auto added =
                proxy.targetLayers.Insert(snow, TerrainTargetLayerSettings(TerrainAllocator()));
            return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }));
    REQUIRE(test.terrains->RenderWeightmap(test.guid, TargetTexture, snow));
    CHECK(test.Last().sources[0].texture.IsNull() && test.Last().sources[1].texture.IsNull());
    REQUIRE(test.rig.GetWorld().Shutdown());
}

// 보이지 않는 지형은 그리는 동안만 텍스처를 만든다. 만들지 못하거나 그리지 못해도 남기지 않는다.
TEST(Terrain_TargetBorrowsHiddenTextures) {
    TargetScene test;
    for (const ObjectHandle component : test.components) {
        REQUIRE(test.rig.On(component,
                            [](TerrainComponent& value) noexcept { value.SetVisibility(false); }));
    }

    REQUIRE(test.rig.Tick());
    REQUIRE(test.heightmap->UserCount() == 0 && test.rig.scene.textureCount == 0);
    const usize from = test.rig.scene.callCount;
    REQUIRE(test.terrains->RenderHeightmap(test.guid, TargetTexture));
    CHECK(test.rig.scene.unknownHandles == 0);
    CHECK(test.rig.scene.Count(SendCall::AddTexture, from) == 1 &&
          test.rig.scene.Count(SendCall::RemoveTexture, from) == 1);
    CHECK(test.heightmap->UserCount() == 0 && test.rig.scene.textureCount == 0);

    test.rig.scene.failDrawToTarget = ErrorCode::NotReady;
    CHECK(test.terrains->RenderHeightmap(test.guid, TargetTexture).Error() == ErrorCode::NotReady);
    CHECK(test.heightmap->UserCount() == 0 && test.rig.scene.textureCount == 0);
    test.rig.scene.failDrawToTarget = ErrorCode::None;
    test.rig.scene.failAddTexture = true;
    CHECK(test.terrains->RenderHeightmap(test.guid, TargetTexture).Error() ==
          ErrorCode::OutOfMemory);
    CHECK(test.heightmap->UserCount() == 0 && test.rig.scene.targetDraws.Size() == 1);
    REQUIRE(test.rig.GetWorld().Shutdown());
}

// region의 component도 같은 지형으로 그린다. 순서는 행 우선이다.
TEST(Terrain_TargetIncludesRegions) {
    TargetScene test;
    const IntVec2 bases[] = {IntVec2{0, -SendQuads}, IntVec2{SendQuads, -SendQuads}};
    Array<ObjectHandle> added(TerrainAllocator());
    const ObjectHandle region =
        SendSpawn<TerrainRegion>(test.rig.GetWorld(), test.desc, bases, added);
    // 높이를 만들기 전에는 그리지 않는다. 구멍이 난 그림을 성공이라고 하지 않는다.
    CHECK(test.terrains->RenderHeightmap(test.guid, TargetTexture).Error() == ErrorCode::NotReady);
    CHECK(test.rig.scene.targetDraws.IsEmpty());
    const SharedPtr<TerrainRenderTexture> other = SendHeightmap(2);
    REQUIRE(SendAssignPair(test.rig.GetWorld(), region, added.View(), other));
    REQUIRE(test.rig.Tick());
    REQUIRE(test.terrains->RenderHeightmap(test.guid, TargetTexture));
    const SendFakeScene::TargetDraw& draw = test.Last();
    REQUIRE(draw.components.Size() == 4);
    CHECK(draw.components[0].sectionBase == bases[0] && draw.components[1].sectionBase == bases[1]);
    CHECK(draw.components[2].sectionBase == TargetBases[0]);
    CHECK(draw.sources[0].texture == other->RenderTexture() &&
          draw.sources[3].texture == test.heightmap->RenderTexture());
    CHECK(draw.wanted.origin == Vec2d(-0.5, -7.5) && draw.wanted.down == Vec2d(0.0, 15.0));
    REQUIRE(test.rig.GetWorld().Shutdown());
}

// 범위 밖의 component는 텍스처를 묻지 않는다. 렌더 자료가 없어도 되고, 숨긴 것을 올리지도 않는다.
TEST(Terrain_TargetSkipsWhatTheAreaDoesNotTouch) {
    TargetScene test;
    const IntVec2 bases[] = {IntVec2{0, -SendQuads}, IntVec2{SendQuads, -SendQuads}};
    Array<ObjectHandle> added(TerrainAllocator());
    // 높이를 아직 만들지 않은 region이다.
    (void)SendSpawn<TerrainRegion>(test.rig.GetWorld(), test.desc, bases, added);
    const Optional<TerrainTargetArea> whole = test.terrains->LoadedTargetArea(test.guid);
    REQUIRE(whole.HasValue());
    TerrainTargetArea area = *whole;
    area.minimum = Vec2d(1.0, 1.0);
    area.maximum = Vec2d(5.0, 5.0);
    REQUIRE(test.terrains->RenderHeightmap(test.guid, TargetTexture, area));
    const SendFakeScene::TargetDraw& draw = test.Last();
    REQUIRE(draw.components.Size() == 4 && draw.sources.Size() == 4);
    CHECK(!draw.components[0].isDrawn && !draw.components[1].isDrawn &&
          draw.components[2].isDrawn && !draw.components[3].isDrawn);
    CHECK(draw.sources[0].texture.IsNull() && draw.sources[3].texture.IsNull() &&
          draw.sources[2].texture == test.heightmap->RenderTexture());

    // 반 칸 둘레까지는 이웃의 것일 수 있다.
    area.minimum = Vec2d(1.0, -0.25);
    CHECK(test.terrains->RenderHeightmap(test.guid, TargetTexture, area).Error() ==
          ErrorCode::NotReady);

    // 범위 밖에만 칠한 layer는 아는 이름이고, 그 텍스처는 가지 않는다.
    const char* const names[] = {"rock"};
    const SharedPtr<TerrainRenderTexture> right = test.Paint(1, names);
    const Name rock = test.rig.fixture.Intern("rock");
    area.minimum = Vec2d(1.0, 1.0);
    REQUIRE(test.terrains->RenderWeightmap(test.guid, TargetTexture, rock, area));
    CHECK(test.Last().sources.Size() == 4 && test.Last().sources[3].texture.IsNull());
    area.maximum = Vec2d(9.0, 5.0);
    REQUIRE(test.terrains->RenderWeightmap(test.guid, TargetTexture, rock, area));
    CHECK(test.Last().sources[3].texture == right->RenderTexture());
    REQUIRE(test.rig.GetWorld().Shutdown());
}

TEST(Terrain_TargetErrors) {
    TargetScene test;
    const Guid unknown{SendGuidHigh, 77};
    CHECK(test.terrains->RenderHeightmap(unknown, TargetTexture).Error() == ErrorCode::NotFound);
    CHECK(!test.terrains->LoadedTargetArea(unknown).HasValue());
    CHECK(test.terrains->RenderWeightmaps(test.guid, TargetTexture, {}).Error() ==
          ErrorCode::InvalidArgument);

    // component가 없는 지형은 범위를 주면 비운 그림이고, 비우면 크기를 알 수 없다.
    SendTerrain bare;
    bare.guidLow = 2;
    Array<ObjectHandle> none(TerrainAllocator());
    REQUIRE(!test.rig.Spawn(bare, {}, none).IsNull());
    const Guid empty{SendGuidHigh, 2};
    CHECK(test.terrains->RenderHeightmap(empty, TargetTexture).Error() == ErrorCode::NotFound);
    TerrainTargetArea area;
    area.maximum = Vec2d(10.0, 10.0);
    REQUIRE(test.terrains->RenderHeightmap(empty, TargetTexture, area));
    CHECK(test.Last().components.IsEmpty() && test.Last().sources.IsEmpty());

    // 렌더 연결이 없는 World(전용 서버)에서는 할 수 없다.
    test.rig.scene.Disconnect();
    CHECK(test.terrains->RenderHeightmap(test.guid, TargetTexture).Error() ==
          ErrorCode::Unsupported);
    REQUIRE(test.rig.GetWorld().Shutdown());
}

} // namespace rocks::test::terrain_target_tests_file
