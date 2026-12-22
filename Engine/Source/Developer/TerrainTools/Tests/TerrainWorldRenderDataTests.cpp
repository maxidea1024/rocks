// World 렌더 자료 처리 시험이다(Docs/Design/Terrain 3.10.3절·3.10.5절 TN4c): 예약이 걸리고 지워지는
// 곳, 배치 전체 만들기, 한 component만 갱신한 결과가 전체 만들기와 byte까지 같음, 자리 없는
// component의 예약, 병합 결과가 없는 component, 되돌린 예약의 번호.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Render/TerrainHeightmap.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainRenderRequests.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainWorldRenderData.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "../../../Runtime/Terrain/Tests/TerrainWorldTestSupport.h"

namespace rocks::test::terrain_world_render_data_tests_file {

namespace {

constexpr int32 DataQuads = 7;
constexpr int32 DataSide = DataQuads + 1;
constexpr int32 DataTexels = DataQuads + 1;
constexpr int32 DataMips = 4;
constexpr usize DataDeltas = 3;
constexpr Guid DataGuid{0x72656e6465726461ull, 1};
// 2 × 2 칸이고 칸 (0, 0)이 묶음 격자의 원점이 아니게 옮긴다.
constexpr IntVec2 DataBases[] = {IntVec2{-7, 7}, IntVec2{0, 7}, IntVec2{-7, 14}, IntVec2{0, 14}};
constexpr usize DataComponents = 4;
constexpr uint16 DataRaise = 900;
constexpr double DataStep = 1.0 / 60.0;

// 칸마다 다른 병합 높이다.
TerrainComponentEditData DataEditData(IntVec2 base) noexcept {
    auto created = TerrainComponentEditData::TryCreate(DataQuads);
    if (!created) {
        platform::Fatal("Terrain render data test edit data could not be created");
    }

    TerrainComponentEditData data = Move(created.Value());
    for (int32 y = 0; y < DataSide; ++y) {
        for (int32 x = 0; x < DataSide; ++x) {
            const int32 value = TerrainHeightCodec::DefaultHeight + (base.x + x) * 11 +
                                (base.y + y) * 23 + (x * y) % 5;
            data.merged.heights[static_cast<usize>(y * DataSide + x)] = static_cast<uint16>(value);
        }
    }

    return data;
}

struct DataScene {
    DataScene() noexcept : components(TerrainAllocator()) {
        ready = fixture.Ready() && Spawn().IsOk();
    }

    Result<void> Spawn() noexcept {
        World& world = GetWorld();
        auto spawned = world.SpawnActorDeferred<Terrain>();
        if (!spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        owner = spawned.Value();
        if (auto set = world.With<TerrainProxy>(owner,
                                                [](TerrainProxy& proxy) noexcept {
                                                    proxy.terrainGuid = DataGuid;
                                                    proxy.componentSizeQuads = DataQuads;
                                                    proxy.subsectionSizeQuads = DataQuads;
                                                    proxy.numSubsections = 1;
                                                });
            !set) {
            return set;
        }

        for (const IntVec2 base : DataBases) {
            auto added = world.AddComponent<TerrainComponent>(owner);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            auto set = world.With<TerrainComponent>(
                added.Value(), [&](TerrainComponent& value) noexcept -> Result<void> {
                    value.sectionBase = base;
                    value.componentSizeQuads = DataQuads;
                    value.subsectionSizeQuads = DataQuads;
                    value.numSubsections = 1;
                    if (auto placed = value.SetRelativeTransform(Transform(
                            Quatd::Identity(), TerrainComponent::ExpectedRelativeLocation(base, {}),
                            Vec3d::One()));
                        !placed) {
                        return placed;
                    }

                    return value.SetEditData(DataEditData(base));
                });
            if (!set) {
                return set;
            }

            if (auto pushed = components.TryPushBack(added.Value()); !pushed) {
                return pushed;
            }
        }

        return world.FinishSpawning(owner);
    }

    World& GetWorld() noexcept {
        return *fixture.world;
    }

    TerrainWorldSubsystem& Subsystem() noexcept {
        return *fixture.Subsystem();
    }

    // component의 heightmap이다(없으면 null).
    SharedPtr<TerrainHeightmap> HeightmapOf(usize index) noexcept {
        SharedPtr<TerrainHeightmap> found;
        CHECK(GetWorld().With<TerrainComponent>(
            components[index],
            [&](TerrainComponent& value) noexcept { found = value.HeightmapSlot().heightmap; }));
        return found;
    }

    // component의 병합 높이를 모두 올린다(통지는 부르는 쪽 몫).
    void Raise(usize index) noexcept {
        CHECK(GetWorld().With<TerrainComponent>(
            components[index], [](TerrainComponent& value) noexcept {
                for (uint16& height : value.EditData()->merged.heights) {
                    height = static_cast<uint16>(height + DataRaise);
                }
            }));
    }

    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    Array<ObjectHandle> components;
    ObjectHandle owner{};
    bool ready = false;
};

// 텍스처의 mip 0 texel에서 높이를 읽는다.
uint16 DataTexelHeight(const TerrainHeightmap& heightmap, IntVec2 texel) noexcept {
    const usize at = static_cast<usize>(texel.y * heightmap.Size().x + texel.x) *
                     TerrainHeightmap::BytesPerTexel;
    const Span<const uint8> bytes = heightmap.MipChain();
    return static_cast<uint16>(bytes[at + 1] | (bytes[at + 2] << 8));
}

bool DataSameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// component가 등록되면 proxy 전체 예약이 걸리고, 처리하면 네 component가 텍스처 하나를 나눈다.
TEST(TerrainTools_RenderDataBuildsTheProxy) {
    DataScene scene;
    REQUIRE(scene.ready);
    TerrainWorldSubsystem& subsystem = scene.Subsystem();
    CHECK(subsystem.HasRenderRequests(DataGuid) && subsystem.RenderRequestSerial() != 0);
    CHECK(!scene.HeightmapOf(0));

    auto built = TerrainWorldRenderData::Process(scene.GetWorld(), DataGuid);
    REQUIRE(built);
    CHECK(built.Value().builtProxies == 1 && built.Value().builtHeightmaps == 1);
    CHECK(built.Value().builtComponents == DataComponents);
    CHECK(built.Value().updatedComponents == 0 && built.Value().skippedComponents == 0);
    CHECK(!subsystem.HasRenderRequests(DataGuid));

    const SharedPtr<TerrainHeightmap> heightmap = scene.HeightmapOf(0);
    REQUIRE(heightmap);
    CHECK(heightmap->Size() == IntVec2(DataTexels * 2, DataTexels * 2));
    CHECK(heightmap->MipCount() == DataMips);
    for (usize index = 0; index < DataComponents; ++index) {
        const IntVec2 base = DataBases[index];
        const IntVec2 offset((base.x + DataQuads) / DataQuads * DataTexels,
                             (base.y - DataQuads) / DataQuads * DataTexels);
        REQUIRE(scene.GetWorld().With<TerrainComponent>(
            scene.components[index], [&](TerrainComponent& value) noexcept {
                const TerrainHeightmapSlot& slot = value.HeightmapSlot();
                CHECK(slot.heightmap == heightmap && slot.texelOffset == offset);
                CHECK(slot.mipToMipMaxDeltas.Size() == DataDeltas);
                CHECK(slot.scaleBias.x == 1.0f / static_cast<float>(DataTexels * 2));
                const Array<uint16>& heights = value.EditData()->merged.heights;
                const IntVec2 last(offset.x + DataQuads, offset.y + DataQuads);
                CHECK(DataTexelHeight(*heightmap, offset) == heights[0]);
                CHECK(DataTexelHeight(*heightmap, last) == heights[heights.Size() - 1]);
                double high = TerrainHeightCodec::ToLocalHeight(heights[0]);
                double low = high;
                for (const uint16 height : heights) {
                    const double local = TerrainHeightCodec::ToLocalHeight(height);
                    high = local > high ? local : high;
                    low = local < low ? local : low;
                }

                CHECK(slot.localBox.max.z == high);
                // 7칸 component는 높이 묶음 하나이고 그 범위가 전체 높이다.
                REQUIRE(slot.heightBlocks.Size() == 1);
                CHECK(slot.heightBlocks[0].x == low && slot.heightBlocks[0].y == high);
            }));
    }

    // 예약이 없으면 아무것도 하지 않는다. 모르는 지형은 NotFound다.
    auto none = TerrainWorldRenderData::Process(scene.GetWorld(), DataGuid);
    REQUIRE(none);
    CHECK(none.Value().builtProxies == 0 && scene.HeightmapOf(0) == heightmap);
    CHECK(TerrainWorldRenderData::Process(scene.GetWorld(), Guid{1, 2}).Error() ==
          ErrorCode::NotFound);
    CHECK(scene.logs.ToolWarnings() == 0 && scene.logs.ToolErrors() == 0);
    REQUIRE(scene.GetWorld().Shutdown());
}

// 높이가 바뀐 component만 갱신하고, 그 텍스처가 처음부터 다시 만든 것과 byte까지 같다.
TEST(TerrainTools_RenderDataPartialUpdateMatchesTheFullBuild) {
    DataScene scene;
    REQUIRE(scene.ready);
    TerrainWorldSubsystem& subsystem = scene.Subsystem();
    REQUIRE(TerrainWorldRenderData::Process(scene.GetWorld(), DataGuid));
    const SharedPtr<TerrainHeightmap> heightmap = scene.HeightmapOf(0);
    REQUIRE(heightmap);

    scene.Raise(1);
    REQUIRE(subsystem.NotifyMergedDataChanged(DataGuid, scene.components[1],
                                              TerrainMergeKind::Weightmap));
    CHECK(!subsystem.HasRenderRequests(DataGuid));
    REQUIRE(subsystem.NotifyMergedDataChanged(DataGuid, scene.components[1],
                                              TerrainMergeKind::Heightmap));
    auto updated = TerrainWorldRenderData::Process(scene.GetWorld(), DataGuid);
    REQUIRE(updated);
    CHECK(updated.Value().updatedComponents == 1 && updated.Value().builtProxies == 0);
    CHECK(scene.HeightmapOf(1) == heightmap);

    REQUIRE(subsystem.RequestRenderData(DataGuid, scene.owner));
    // 전체 예약이 같은 proxy의 component 예약을 대신한다.
    REQUIRE(subsystem.RequestRenderHeightmap(DataGuid, scene.components[1]));
    auto rebuilt = TerrainWorldRenderData::Process(scene.GetWorld(), DataGuid);
    REQUIRE(rebuilt);
    CHECK(rebuilt.Value().builtProxies == 1 && rebuilt.Value().updatedComponents == 0);
    const SharedPtr<TerrainHeightmap> full = scene.HeightmapOf(1);
    REQUIRE(full);
    CHECK(!(full == heightmap));
    CHECK(DataSameBytes(full->MipChain(), heightmap->MipChain()));
    REQUIRE(scene.GetWorld().Shutdown());
}

// 자리가 없는 component의 예약은 그 proxy를 모두 다시 만든다. 병합 결과가 없는 component는 Warning
// 한 번으로 건너뛰고 나머지를 만든다.
TEST(TerrainTools_RenderDataPromotesAndSkips) {
    DataScene scene;
    REQUIRE(scene.ready);
    TerrainWorldSubsystem& subsystem = scene.Subsystem();
    World& world = scene.GetWorld();
    TerrainRenderRequests taken;
    REQUIRE(subsystem.TakeRenderRequests(DataGuid, taken));
    REQUIRE(subsystem.RequestRenderHeightmap(DataGuid, scene.components[2]));
    auto promoted = TerrainWorldRenderData::Process(world, DataGuid);
    REQUIRE(promoted);
    CHECK(promoted.Value().builtProxies == 1 && promoted.Value().builtComponents == DataComponents);

    // 편집 소스를 비우면 전체 예약이 걸린다.
    REQUIRE(world.With<TerrainComponent>(
        scene.components[3], [](TerrainComponent& value) noexcept { value.ResetEditData(); }));
    REQUIRE(subsystem.HasRenderRequests(DataGuid));
    auto skipped = TerrainWorldRenderData::Process(world, DataGuid);
    REQUIRE(skipped);
    CHECK(skipped.Value().skippedComponents == 1);
    CHECK(skipped.Value().builtComponents == DataComponents - 1);
    CHECK(!scene.HeightmapOf(3) && scene.HeightmapOf(0));
    CHECK(!subsystem.HasRenderRequests(DataGuid) && scene.logs.ToolWarnings() == 1);
    REQUIRE(world.Shutdown());
}

// 꺼낸 순서와 되돌리기, 사라진 component와 proxy의 예약이다.
TEST(TerrainTools_RenderDataRequests) {
    DataScene scene;
    REQUIRE(scene.ready);
    TerrainWorldSubsystem& subsystem = scene.Subsystem();
    World& world = scene.GetWorld();
    TerrainRenderRequests taken;
    REQUIRE(subsystem.TakeRenderRequests(DataGuid, taken));
    CHECK(taken.proxies.Size() == 1 && taken.proxies[0] == scene.owner);
    CHECK(taken.components.IsEmpty() && !subsystem.HasRenderRequests(DataGuid));

    // 칸 키 행 우선 순서로 꺼낸다.
    for (usize index = DataComponents; index-- > 0;) {
        REQUIRE(subsystem.RequestRenderHeightmap(DataGuid, scene.components[index]));
    }

    const uint64 serial = subsystem.RenderRequestSerial();
    REQUIRE(subsystem.TakeRenderRequests(DataGuid, taken));
    REQUIRE(taken.components.Size() == DataComponents && taken.proxies.IsEmpty());
    for (usize index = 0; index < DataComponents; ++index) {
        CHECK(taken.components[index] == scene.components[index]);
    }

    // 되돌리기는 번호를 올리지 않는다. 제거한 component의 예약은 사라지고 proxy 전체 예약이 걸린다.
    REQUIRE(subsystem.RestoreRenderRequests(DataGuid, taken));
    CHECK(subsystem.HasRenderRequests(DataGuid) && subsystem.RenderRequestSerial() == serial);
    REQUIRE(world.DestroyComponent(scene.components[0]));
    REQUIRE(world.Tick(DataStep));
    CHECK(subsystem.RenderRequestSerial() != serial);
    TerrainRenderRequests after;
    REQUIRE(subsystem.TakeRenderRequests(DataGuid, after));
    CHECK(after.proxies.Size() == 1 && after.components.IsEmpty());
    REQUIRE(subsystem.RestoreRenderRequests(DataGuid, taken));
    REQUIRE(subsystem.TakeRenderRequests(DataGuid, after));
    CHECK(after.components.Size() == DataComponents - 1);

    CHECK(subsystem.RequestRenderHeightmap(DataGuid, scene.components[0]).Error() ==
          ErrorCode::NotFound);
    CHECK(subsystem.RequestRenderData(Guid{1, 2}, scene.owner).Error() == ErrorCode::NotFound);
    CHECK(!subsystem.HasRenderRequests(Guid{1, 2}));
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::terrain_world_render_data_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
