// World weightmap 처리 시험이다(Docs/Design/Terrain 14.7.2절 TN5e2): 전체 만들기가 텍스처를 나누는
// 모양과 byte, 내용만 갱신한 텍스처 = 전체 만들기, 배치가 바뀐 component와 그 이웃만 새 텍스처,
// 손상된 배치와 평면.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/World/TerrainRenderRequests.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TerrainTools/World/TerrainWorldRenderData.h>
#include <TestSupport/Test.h>

#include "TerrainWorldRenderTestSupport.h"

namespace rocks::test::terrain_world_render_weight_tests_file {

using namespace rocks::test::terrain_world_render;

namespace {

constexpr uint64 WeightGuidHigh = 0x7765696768746c79ull;
constexpr AssetId WeightGrass{Guid{WeightGuidHigh, 1}};
constexpr AssetId WeightRock{Guid{WeightGuidHigh, 2}};
constexpr AssetId WeightSand{Guid{WeightGuidHigh, 3}};
constexpr usize WeightChannels = 4;

struct WeightPlace {
    AssetId layer;
    int32 texture;
    int32 channel;
};

// component마다의 배치다. 0·1은 한 텍스처의 채널을 나누고 2는 혼자 쓰며 3은 칠하지 않았다.
constexpr WeightPlace WeightFirst[] = {{WeightGrass, 0, 0}, {WeightRock, 0, 1}};
constexpr WeightPlace WeightSecond[] = {{WeightGrass, 0, 2}, {WeightRock, 0, 3}};
constexpr WeightPlace WeightThird[] = {{WeightGrass, 0, 0}};

struct WeightScene {
    WeightScene() noexcept {
        ready =
            data.ready && Place(0, WeightFirst) && Place(1, WeightSecond) && Place(2, WeightThird);
        for (uint8 index = 0; index < DataComponents && ready; ++index) {
            ready = Paint(index, WeightGrass, static_cast<uint8>(20 + index * 10)) &&
                    Paint(index, WeightRock, static_cast<uint8>(25 + index * 10));
        }
    }

    // component의 배치 필드를 바꾼다.
    bool Place(usize index, Span<const WeightPlace> places) noexcept {
        auto set = data.GetWorld().With<TerrainComponent>(
            data.components[index], [&](TerrainComponent& value) noexcept -> Result<void> {
                value.weightmapLayerAllocations.Clear();
                for (const WeightPlace& place : places) {
                    TerrainWeightmapAllocation allocation(TerrainAllocator());
                    allocation.layerInfo.asset = place.layer;
                    allocation.textureIndex = place.texture;
                    allocation.channel = place.channel;
                    if (auto added = value.weightmapLayerAllocations.TryPushBack(Move(allocation));
                        !added) {
                        return added;
                    }
                }

                return Result<void>::Success();
            });
        return set.IsOk();
    }

    // 병합 결과의 layer weight를 정점마다 다른 값(first부터)으로 채운다.
    bool Paint(usize index, AssetId layer, uint8 first) noexcept {
        auto set = data.GetWorld().With<TerrainComponent>(
            data.components[index], [&](TerrainComponent& value) noexcept -> Result<void> {
                Array<TerrainMergedWeights>& weights = value.EditData()->merged.weights;
                TerrainMergedWeights* target = nullptr;
                for (TerrainMergedWeights& existing : weights) {
                    target = existing.layerInfo == layer ? &existing : target;
                }

                if (target == nullptr) {
                    if (auto added = weights.TryEmplaceBack(); !added) {
                        return Result<void>::Failure(added.Error());
                    }

                    target = &weights.Last();
                    target->layerInfo = layer;
                }

                if (auto resized =
                        target->weights.TryResize(static_cast<usize>(DataSide) * DataSide);
                    !resized) {
                    return resized;
                }

                for (usize vertex = 0; vertex < target->weights.Size(); ++vertex) {
                    target->weights[vertex] = static_cast<uint8>(first + vertex);
                }

                return Result<void>::Success();
            });
        return set.IsOk();
    }

    Result<TerrainRenderDataOutcome> Process() noexcept {
        return TerrainWorldRenderData::Process(data.GetWorld(), DataGuid);
    }

    bool Request(usize index) noexcept {
        return data.Subsystem().RequestRenderWeightmap(DataGuid, data.components[index]).IsOk();
    }

    SharedPtr<const TerrainWeightmaps> SetOf(usize index) noexcept {
        SharedPtr<const TerrainWeightmaps> found;
        CHECK(data.GetWorld().With<TerrainComponent>(
            data.components[index],
            [&](TerrainComponent& value) noexcept { found = value.Weightmaps(); }));
        return found;
    }

    // component가 쓰는 텍스처의 자기 채널이 병합 결과와 같은지다(mip 0, subsection 하나라 정점 =
    // texel). 병합 결과에 없는 layer의 채널은 0이어야 한다.
    bool MatchesMerged(usize index) noexcept {
        const SharedPtr<const TerrainWeightmaps> set = SetOf(index);
        bool same = static_cast<bool>(set);
        CHECK(data.GetWorld().With<TerrainComponent>(
            data.components[index], [&](TerrainComponent& value) noexcept {
                if (!same) {
                    return;
                }

                for (const TerrainWeightmapAllocation& allocation : set->allocations) {
                    const TerrainMergedWeights* merged = nullptr;
                    for (const TerrainMergedWeights& layer : value.EditData()->merged.weights) {
                        merged = layer.layerInfo == allocation.layerInfo.asset ? &layer : merged;
                    }

                    const Span<const uint8> texels =
                        set->textures[static_cast<usize>(allocation.textureIndex)]->MipChain();
                    const usize byte = TerrainRenderData::WeightChannelByte(allocation.channel);
                    for (usize vertex = 0; vertex < static_cast<usize>(DataSide) * DataSide;
                         ++vertex) {
                        const uint8 expected = merged != nullptr ? merged->weights[vertex] : 0;
                        same = same && texels[vertex * WeightChannels + byte] == expected;
                    }
                }
            }));
        return same;
    }

    DataScene data;
    bool ready = false;
};

} // namespace

// proxy 전체 만들기는 heightmap과 함께 weightmap을 만든다. 채널이 겹치지 않는 두 component가 한
// 장을 나누고, 칠하지 않은 component는 빈 묶음이다.
TEST(TerrainTools_RenderWeightsBuildTheProxy) {
    WeightScene scene;
    REQUIRE(scene.ready);
    auto built = scene.Process();
    REQUIRE(built);
    CHECK(built.Value().builtProxies == 1 && built.Value().builtWeightmaps == 2);
    CHECK(built.Value().weightProxies == 0 && built.Value().updatedWeights == 0);
    const SharedPtr<const TerrainWeightmaps> first = scene.SetOf(0);
    const SharedPtr<const TerrainWeightmaps> second = scene.SetOf(1);
    const SharedPtr<const TerrainWeightmaps> third = scene.SetOf(2);
    const SharedPtr<const TerrainWeightmaps> last = scene.SetOf(3);
    REQUIRE(first && second && third && last);
    REQUIRE(first->textures.Size() == 1 && second->textures.Size() == 1 &&
            third->textures.Size() == 1);
    CHECK(first->textures[0] == second->textures[0]);
    CHECK(!(first->textures[0] == third->textures[0]));
    CHECK(last->textures.IsEmpty() && last->allocations.IsEmpty());
    CHECK(third->textures[0]->Size() == IntVec2(DataTexels, DataTexels));
    CHECK(third->textures[0]->MipCount() == DataMips);
    for (usize index = 0; index < DataComponents; ++index) {
        CHECK(scene.MatchesMerged(index));
    }

    // 아무도 쓰지 않는 채널은 0이다.
    const Span<const uint8> texels = third->textures[0]->MipChain();
    CHECK(texels[TerrainRenderData::WeightChannelByte(1)] == 0 &&
          texels[TerrainRenderData::WeightChannelByte(3)] == 0);
    CHECK(scene.data.logs.ToolErrors() == 0);
    REQUIRE(scene.data.GetWorld().Shutdown());
}

// 배치가 그대로면 텍스처 객체와 묶음을 그대로 두고 내용만 고친다. 결과는 처음부터 다시 만든 것과
// byte까지 같고, 한 텍스처를 나누는 component가 함께 바뀌어도 한 번만 고친다.
TEST(TerrainTools_RenderWeightsContentUpdateMatchesTheFullBuild) {
    WeightScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Process());
    const SharedPtr<const TerrainWeightmaps> before[] = {scene.SetOf(0), scene.SetOf(1),
                                                         scene.SetOf(2)};
    REQUIRE(scene.Paint(0, WeightGrass, 90) && scene.Paint(1, WeightRock, 140));
    REQUIRE(scene.Request(0) && scene.Request(1));
    auto updated = scene.Process();
    REQUIRE(updated);
    CHECK(updated.Value().updatedWeightmaps == 1 && updated.Value().updatedWeights == 2);
    CHECK(updated.Value().builtWeightmaps == 0 && updated.Value().builtProxies == 0);
    for (usize index = 0; index < 3; ++index) {
        CHECK(scene.SetOf(index) == before[index] && scene.MatchesMerged(index));
    }

    // 병합 결과에서 사라진 layer의 채널은 0이 된다.
    REQUIRE(scene.data.GetWorld().With<TerrainComponent>(
        scene.data.components[2],
        [](TerrainComponent& value) noexcept { value.EditData()->merged.weights.Clear(); }));
    REQUIRE(scene.Request(2));
    REQUIRE(scene.Process());
    CHECK(scene.SetOf(2) == before[2] && scene.MatchesMerged(2));

    REQUIRE(scene.data.Subsystem().RequestRenderData(DataGuid, scene.data.owner));
    REQUIRE(scene.Process());
    for (usize index = 0; index < 3; ++index) {
        const SharedPtr<const TerrainWeightmaps> full = scene.SetOf(index);
        REQUIRE(full && full->textures.Size() == 1);
        CHECK(!(full->textures[0] == before[index]->textures[0]));
        CHECK(DataSameBytes(full->textures[0]->MipChain(), before[index]->textures[0]->MipChain()));
    }

    REQUIRE(scene.data.GetWorld().Shutdown());
}

// 배치가 바뀐 component와 텍스처를 나누던 이웃은 새 텍스처를 받고, 나머지는 묶음 객체가 그대로다.
// 옛 텍스처의 내용은 건드리지 않는다(아직 옛 조합이 그것으로 그린다).
TEST(TerrainTools_RenderWeightsRebuildOnlyTheSharedTextures) {
    WeightScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Process());
    const SharedPtr<const TerrainWeightmaps> before[] = {scene.SetOf(0), scene.SetOf(1),
                                                         scene.SetOf(2), scene.SetOf(3)};
    Array<uint8> oldBytes(TerrainAllocator());
    REQUIRE(oldBytes.TryAppend(before[0]->textures[0]->MipChain()));

    // component 1에 layer가 늘어 채널이 모자란다: 0과 나누지 못하고 자기 텍스처를 쓴다.
    const WeightPlace grown[] = {{WeightGrass, 0, 0}, {WeightRock, 0, 1}, {WeightSand, 0, 2}};
    REQUIRE(scene.Place(1, grown) && scene.Paint(1, WeightSand, 60) && scene.Request(1));
    auto rebuilt = scene.Process();
    REQUIRE(rebuilt);
    CHECK(rebuilt.Value().weightProxies == 1 && rebuilt.Value().builtProxies == 0);
    CHECK(rebuilt.Value().builtWeightmaps == 2 && rebuilt.Value().replacedWeights == 2);
    CHECK(rebuilt.Value().updatedWeightmaps == 0);
    CHECK(!(scene.SetOf(0) == before[0]) && !(scene.SetOf(1) == before[1]));
    CHECK(scene.SetOf(2) == before[2] && scene.SetOf(3) == before[3]);
    CHECK(!(scene.SetOf(0)->textures[0] == scene.SetOf(1)->textures[0]));
    CHECK(DataSameBytes(before[0]->textures[0]->MipChain(), oldBytes.View()));
    for (usize index = 0; index < DataComponents; ++index) {
        CHECK(scene.MatchesMerged(index));
    }

    // 혼자 쓰는 component가 바뀌면 그것만 새로 만든다. 칠하지 않은 component를 칠해도 같다.
    const SharedPtr<const TerrainWeightmaps> kept[] = {scene.SetOf(0), scene.SetOf(1)};
    const WeightPlace moved[] = {{WeightGrass, 0, 1}};
    const WeightPlace painted[] = {{WeightRock, 0, 0}};
    REQUIRE(scene.Place(2, moved) && scene.Place(3, painted));
    REQUIRE(scene.Request(2) && scene.Request(3));
    auto pair = scene.Process();
    REQUIRE(pair);
    CHECK(pair.Value().builtWeightmaps == 1 && pair.Value().replacedWeights == 2);
    CHECK(scene.SetOf(0) == kept[0] && scene.SetOf(1) == kept[1]);
    REQUIRE(scene.SetOf(2)->textures.Size() == 1 && scene.SetOf(3)->textures.Size() == 1);
    CHECK(scene.SetOf(2)->textures[0] == scene.SetOf(3)->textures[0]);
    CHECK(scene.MatchesMerged(2) && scene.MatchesMerged(3));

    // 칠을 모두 지우면 빈 묶음이다.
    REQUIRE(scene.Place(2, {}) && scene.Request(2));
    REQUIRE(scene.Process());
    CHECK(scene.SetOf(2) && scene.SetOf(2)->textures.IsEmpty());
    CHECK(scene.MatchesMerged(3) && scene.data.logs.ToolErrors() == 0);
    REQUIRE(scene.data.GetWorld().Shutdown());
}

// 배치가 바뀐 것과 weight만 바뀐 것을 함께 처리한다. weight만 바뀐 component는 이웃과 나누지 않는
// 한 텍스처 객체와 묶음을 지키고 내용만 새 값이다.
TEST(TerrainTools_RenderWeightsMixAllocationAndContentChanges) {
    WeightScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Process());
    const SharedPtr<const TerrainWeightmaps> before[] = {scene.SetOf(0), scene.SetOf(1),
                                                         scene.SetOf(2)};
    const WeightPlace grown[] = {{WeightGrass, 0, 0}, {WeightRock, 0, 1}, {WeightSand, 0, 2}};
    REQUIRE(scene.Place(1, grown) && scene.Paint(1, WeightSand, 60));
    REQUIRE(scene.Paint(0, WeightRock, 77) && scene.Paint(2, WeightGrass, 99));
    REQUIRE(scene.Request(0) && scene.Request(1) && scene.Request(2));
    auto mixed = scene.Process();
    REQUIRE(mixed);
    CHECK(mixed.Value().weightProxies == 1 && mixed.Value().builtWeightmaps == 2);
    CHECK(mixed.Value().replacedWeights == 2 && mixed.Value().updatedWeights == 2);
    CHECK(!(scene.SetOf(0) == before[0]) && !(scene.SetOf(1) == before[1]));
    CHECK(scene.SetOf(2) == before[2]);
    for (usize index = 0; index < DataComponents; ++index) {
        CHECK(scene.MatchesMerged(index));
    }

    CHECK(!scene.data.Subsystem().HasRenderRequests(DataGuid));
    REQUIRE(scene.data.GetWorld().Shutdown());
}

// 텍스처 둘을 쓰는 component는 이웃과 나누던 것만 새로 받는다.
TEST(TerrainTools_RenderWeightsKeepUnsharedTextures) {
    WeightScene scene;
    REQUIRE(scene.ready);
    const WeightPlace full[] = {{WeightGrass, 0, 0},
                                {WeightRock, 0, 1},
                                {WeightSand, 0, 2},
                                {AssetId{Guid{WeightGuidHigh, 4}}, 0, 3},
                                {AssetId{Guid{WeightGuidHigh, 5}}, 1, 0}};
    const WeightPlace beside[] = {{WeightGrass, 0, 1}};
    REQUIRE(scene.Place(0, full) && scene.Place(1, beside) && scene.Place(2, {}));
    REQUIRE(scene.Process());
    const SharedPtr<const TerrainWeightmaps> before = scene.SetOf(0);
    REQUIRE(before && before->textures.Size() == 2);
    CHECK(before->textures[1] == scene.SetOf(1)->textures[0]);

    const WeightPlace changed[] = {{WeightRock, 0, 2}};
    REQUIRE(scene.Place(1, changed) && scene.Request(1));
    REQUIRE(scene.Process());
    const SharedPtr<const TerrainWeightmaps> after = scene.SetOf(0);
    REQUIRE(after && after->textures.Size() == 2);
    CHECK(!(after == before) && after->textures[0] == before->textures[0]);
    CHECK(!(after->textures[1] == before->textures[1]));
    CHECK(after->textures[1] == scene.SetOf(1)->textures[0]);
    CHECK(scene.MatchesMerged(0) && scene.MatchesMerged(1));
    REQUIRE(scene.data.GetWorld().Shutdown());
}

// 손상된 배치는 그 component만 칠 layer 없이 그린다. 평면 크기가 틀리면 아무것도 바꾸지 않고
// 예약을 되돌린다.
TEST(TerrainTools_RenderWeightsReportDamage) {
    WeightScene scene;
    REQUIRE(scene.ready);
    const WeightPlace twice[] = {{WeightGrass, 0, 0}, {WeightRock, 0, 0}};
    REQUIRE(scene.Place(0, twice));
    auto built = scene.Process();
    REQUIRE(built);
    CHECK(scene.data.logs.ToolErrors() == 1 && built.Value().builtComponents == DataComponents);
    CHECK(scene.SetOf(0) && scene.SetOf(0)->textures.IsEmpty());
    CHECK(scene.MatchesMerged(1) && scene.MatchesMerged(2));

    // 배치를 고치면 다음 weight 예약이 되찾는다.
    REQUIRE(scene.Place(0, WeightFirst) && scene.Request(0));
    REQUIRE(scene.Process());
    CHECK(scene.MatchesMerged(0) && scene.data.logs.ToolErrors() == 1);

    const SharedPtr<const TerrainWeightmaps> before = scene.SetOf(2);
    REQUIRE(scene.data.GetWorld().With<TerrainComponent>(
        scene.data.components[2], [](TerrainComponent& value) noexcept {
            return value.EditData()->merged.weights[0].weights.TryPopBack();
        }));
    REQUIRE(scene.Request(2));
    CHECK(scene.Process().Error() == ErrorCode::CorruptData);
    CHECK(scene.data.logs.ToolErrors() == 2 && scene.SetOf(2) == before);
    CHECK(scene.data.Subsystem().HasRenderRequests(DataGuid));
    REQUIRE(scene.Place(2, WeightFirst));
    CHECK(scene.Process().Error() == ErrorCode::CorruptData);
    CHECK(scene.data.logs.ToolErrors() == 3 && scene.SetOf(2) == before);

    // 크기를 고치면 되돌린 예약으로 이어 간다.
    REQUIRE(scene.Paint(2, WeightGrass, 5));
    REQUIRE(scene.Process());
    CHECK(scene.MatchesMerged(2) && !scene.data.Subsystem().HasRenderRequests(DataGuid));
    REQUIRE(scene.data.GetWorld().Shutdown());
}

} // namespace rocks::test::terrain_world_render_weight_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
